/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Ronny Krueger
 */
/*
 * blame.c -- see blame.h.
 *
 * All commits reachable from the start commit are read once (oid and
 * parents only) into a node table with a small hash index: VcsOidSet
 * searches linearly, which a history of a few thousand commits would
 * turn into minutes on a 68020. Each node gets its generation number;
 * handling the nodes by falling generation puts every child before its
 * parents. Open lines travel down as (index in the result, line in this
 * node's version) pairs. Nothing here recurses, and every larger buffer
 * is on the heap (the Amiga stack is 64 KB).
 */
#include "blame.h"
#include "objstore.h"
#include "object.h"
#include "ui_hooks.h"
#include "vcsname.h"

#include <stdlib.h>
#include <string.h>

/* ---- commit -> file ------------------------------------------------ */

int vcs_commit_find_file(const VcsObjStore *store, const VcsOid *commit, const char *path, VcsOid *blob)
{
    VcsObjType type;
    void *data;
    long len;
    VcsCommit c;
    VcsOid cur;
    const char *p = path;

    if (!vcsobjstore_read(store, commit, &type, &data, &len)) return -1;
    vcs_commit_init(&c);
    if (type != VCS_OBJ_COMMIT || !vcs_commit_decode(data, len, &c)) { free(data); vcs_commit_free(&c); return -1; }
    free(data);
    cur = c.tree;
    vcs_commit_free(&c);

    for (;;) {
        char seg[256];
        size_t n = strcspn(p, "/");
        VcsTree tree;
        const VcsTreeEntry *e;
        int last;

        if (n == 0 || n >= sizeof(seg)) return 0;
        memcpy(seg, p, n);
        seg[n] = '\0';
        last = p[n] == '\0';

        if (!vcsobjstore_read(store, &cur, &type, &data, &len)) return -1;
        vcs_tree_init(&tree);
        if (type != VCS_OBJ_TREE || !vcs_tree_decode(data, len, &tree)) {
            free(data); vcs_tree_free(&tree); return -1;
        }
        free(data);
        e = vcs_tree_find(&tree, seg);
        if (!e || e->is_dir != !last) { vcs_tree_free(&tree); return 0; }
        cur = e->oid;
        vcs_tree_free(&tree);
        if (last) { *blob = cur; return 1; }
        p += n + 1;
    }
}

/* ---- node table ---------------------------------------------------- */

typedef struct {
    long final;   /* index into VcsBlame.blame */
    long line;    /* 0-based line in this node's version of the file */
} OpenLine;

typedef struct {
    VcsOid    oid;
    VcsOid    parents[VCS_MAX_PARENTS];
    int       nparents;
    long      gen;     /* 0 = not known yet */
    OpenLine *open;
    long      nopen, capopen;
} Node;

typedef struct {
    Node *items;
    long  n, cap;
    long *index;       /* open addressing, -1 = empty, size mask + 1 */
    unsigned long mask;
} NodeTable;

static unsigned long oid_hash(const VcsOid *o)
{
    return ((unsigned long)o->b[0] << 24) | ((unsigned long)o->b[1] << 16)
         | ((unsigned long)o->b[2] << 8) | (unsigned long)o->b[3];
}

static long table_find(const NodeTable *t, const VcsOid *o)
{
    unsigned long h;
    if (!t->index) return -1;
    for (h = oid_hash(o) & t->mask; t->index[h] >= 0; h = (h + 1) & t->mask)
        if (vcs_oid_equal(&t->items[t->index[h]].oid, o)) return t->index[h];
    return -1;
}

static int table_rehash(NodeTable *t, unsigned long size)
{
    long *idx = (long *)malloc(sizeof(long) * size);
    long i;
    if (!idx) return 0;
    for (i = 0; i < (long)size; i++) idx[i] = -1;
    free(t->index);
    t->index = idx;
    t->mask = size - 1;
    for (i = 0; i < t->n; i++) {
        unsigned long h = oid_hash(&t->items[i].oid) & t->mask;
        while (idx[h] >= 0) h = (h + 1) & t->mask;
        idx[h] = i;
    }
    return 1;
}

/* adds a node (not present yet); returns its index or -1 */
static long table_add(NodeTable *t, const VcsOid *o)
{
    Node *nd;
    if (t->n == t->cap) {
        long nc = t->cap ? t->cap * 2 : 64;
        Node *ni = (Node *)realloc(t->items, sizeof(Node) * (size_t)nc);
        if (!ni) return -1;
        t->items = ni;
        t->cap = nc;
    }
    if (!t->index || (unsigned long)(t->n + 1) * 2 > t->mask + 1) {
        unsigned long size = t->index ? (t->mask + 1) * 2 : 256;
        if (!table_rehash(t, size)) return -1;
    }
    nd = &t->items[t->n];
    memset(nd, 0, sizeof(*nd));
    nd->oid = *o;
    {
        unsigned long h = oid_hash(o) & t->mask;
        while (t->index[h] >= 0) h = (h + 1) & t->mask;
        t->index[h] = t->n;
    }
    return t->n++;
}

static void table_free(NodeTable *t)
{
    long i;
    for (i = 0; i < t->n; i++) free(t->items[i].open);
    free(t->items);
    free(t->index);
    memset(t, 0, sizeof(*t));
}

static int open_push(Node *nd, long final, long line)
{
    if (nd->nopen == nd->capopen) {
        long nc = nd->capopen ? nd->capopen * 2 : 16;
        OpenLine *no = (OpenLine *)realloc(nd->open, sizeof(OpenLine) * (size_t)nc);
        if (!no) return 0;
        nd->open = no;
        nd->capopen = nc;
    }
    nd->open[nd->nopen].final = final;
    nd->open[nd->nopen].line = line;
    nd->nopen++;
    return 1;
}

/* Reads every commit reachable from start into t (iterative). */
static int collect(const VcsObjStore *store, const VcsOid *start, NodeTable *t)
{
    VcsOid *stack = NULL;
    long sn = 0, scap = 0;
    int ok = 1;

    stack = (VcsOid *)malloc(sizeof(VcsOid) * 64);
    if (!stack) return 0;
    scap = 64;
    stack[sn++] = *start;

    while (sn > 0 && ok) {
        VcsOid cur = stack[--sn];
        VcsObjType type;
        void *data;
        long len, idx;
        VcsCommit c;
        int p;

        if (table_find(t, &cur) >= 0) continue;
        if (!vcsobjstore_read(store, &cur, &type, &data, &len)) { ok = 0; break; }
        vcs_commit_init(&c);
        if (type != VCS_OBJ_COMMIT || !vcs_commit_decode(data, len, &c)) {
            free(data); vcs_commit_free(&c); ok = 0; break;
        }
        free(data);
        idx = table_add(t, &cur);
        if (idx < 0) { vcs_commit_free(&c); ok = 0; break; }
        t->items[idx].nparents = c.nparents;
        for (p = 0; p < c.nparents; p++) {
            t->items[idx].parents[p] = c.parents[p];
            if (sn == scap) {
                VcsOid *ns = (VcsOid *)realloc(stack, sizeof(VcsOid) * (size_t)(scap * 2));
                if (!ns) { ok = 0; break; }
                stack = ns;
                scap *= 2;
            }
            stack[sn++] = c.parents[p];
        }
        vcs_commit_free(&c);
    }
    free(stack);
    return ok;
}

/* gen = 1 + max(gen of the parents), iterative depth-first. A node is
 * pushed once (gen -1 = on the stack) and only one waiting parent at a
 * time, so the stack is a path through the graph: never deeper than n. */
static int generations(NodeTable *t, long root)
{
    long *stack = (long *)malloc(sizeof(long) * (size_t)(t->n + 1));
    long sn = 0;
    if (!stack) return 0;
    t->items[root].gen = -1;
    stack[sn++] = root;
    while (sn > 0) {
        Node *nd = &t->items[stack[sn - 1]];
        long g = 0;
        int p, pending = 0;
        for (p = 0; p < nd->nparents; p++) {
            long pi = table_find(t, &nd->parents[p]);
            if (pi < 0) continue;
            if (t->items[pi].gen == 0) {
                if (sn > t->n) { free(stack); return 0; }   /* cannot happen in a DAG */
                t->items[pi].gen = -1;
                stack[sn++] = pi;
                pending = 1;
                break;
            }
            if (t->items[pi].gen < 0) { free(stack); return 0; }   /* a cycle: broken store */
            if (t->items[pi].gen > g) g = t->items[pi].gen;
        }
        if (!pending) { nd->gen = g + 1; sn--; }
    }
    free(stack);
    return 1;
}

static const NodeTable *g_sort_table;
static int by_gen_desc(const void *a, const void *b)
{
    long ga = g_sort_table->items[*(const long *)a].gen;
    long gb = g_sort_table->items[*(const long *)b].gen;
    return ga < gb ? 1 : ga > gb ? -1 : 0;
}

/* ---- the file in a commit ------------------------------------------ */

typedef struct {
    int      found;     /* 1: file present and text */
    VcsOid   blob;
    char    *data;
    long     len;
    VcsLines lines;
} Version;

static void version_free(Version *v)
{
    free(v->data);
    vcs_lines_free(&v->lines);
    memset(v, 0, sizeof(*v));
}

/* 1 = loaded (v->found says whether it is usable), 0 = read error */
static int version_load(const VcsObjStore *store, const VcsOid *commit, const char *path, Version *v)
{
    VcsObjType type;
    int r;
    memset(v, 0, sizeof(*v));
    r = vcs_commit_find_file(store, commit, path, &v->blob);
    if (r < 0) return 0;
    if (r == 0) return 1;
    if (!vcsobjstore_read(store, &v->blob, &type, (void **)&v->data, &v->len)) return 0;
    if (type != VCS_OBJ_BLOB || !vcs_diff_is_text(v->data, v->len)) return 1;
    if (!vcs_lines_split(v->data, v->len, &v->lines)) return 0;
    v->found = 1;
    return 1;
}

/* ---- blame --------------------------------------------------------- */

void vcs_blame_free(VcsBlame *b)
{
    free(b->data);
    vcs_lines_free(&b->lines);
    free(b->blame);
    memset(b, 0, sizeof(*b));
}

static void settle(VcsBlame *out, const Node *nd, long from)
{
    long k;
    for (k = from; k < nd->nopen; k++) {
        out->blame[nd->open[k].final].commit = nd->oid;
        out->blame[nd->open[k].final].orig_line = nd->open[k].line + 1;
    }
}

int vcs_blame(VcsRepo *repo, const VcsOid *start, const char *path, long max_commits, VcsBlame *out)
{
    NodeTable t;
    long *order = NULL, root, i, open_total, *map = NULL;
    char *passed = NULL;
    Version cv;
    int ok = 0;

    memset(out, 0, sizeof(*out));
    memset(&t, 0, sizeof(t));
    memset(&cv, 0, sizeof(cv));

    /* the file at start */
    {
        VcsOid blob;
        VcsObjType type;
        int r = vcs_commit_find_file(&repo->store, start, path, &blob);
        if (r <= 0) {
            ui_notify(UI_ERROR, r < 0 ? "amivcs: cannot read the commit" : "amivcs: no such file '%s' in that commit",
                      vcs_shown(path));
            return 0;
        }
        if (!vcsobjstore_read(&repo->store, &blob, &type, (void **)&out->data, &out->len)) return 0;
        if (!vcs_diff_is_text(out->data, out->len)) {
            ui_notify(UI_ERROR, "amivcs: '%s' is a binary file (or larger than %ld KB)",
                      vcs_shown(path), VCS_DIFF_MAX_BYTES / 1024);
            return 0;
        }
        if (!vcs_lines_split(out->data, out->len, &out->lines)) return 0;
        out->blame = (VcsBlameLine *)calloc((size_t)(out->lines.n ? out->lines.n : 1), sizeof(VcsBlameLine));
        if (!out->blame) return 0;
        if (out->lines.n == 0) return 1;
    }

    if (!collect(&repo->store, start, &t)) { ui_notify(UI_ERROR, "amivcs: cannot read the history"); goto done; }
    root = table_find(&t, start);
    if (root < 0 || !generations(&t, root)) goto done;

    order = (long *)malloc(sizeof(long) * (size_t)t.n);
    if (!order) goto done;
    for (i = 0; i < t.n; i++) order[i] = i;
    g_sort_table = &t;
    qsort(order, (size_t)t.n, sizeof(long), by_gen_desc);

    for (i = 0; i < out->lines.n; i++)
        if (!open_push(&t.items[root], i, i)) goto done;
    open_total = out->lines.n;

    for (i = 0; i < t.n && open_total > 0; i++) {
        Node *nd = &t.items[order[i]];
        long k;
        int p;

        if (nd->nopen == 0) continue;
        if (max_commits > 0 && out->commits >= max_commits) {
            out->truncated = 1;
            settle(out, nd, 0);
            open_total -= nd->nopen;
            nd->nopen = 0;
            continue;
        }
        out->commits++;
        if (!ui_progress(out->commits, t.n, "Blame")) {
            ui_notify(UI_WARN, "amivcs: blame cancelled");
            goto done;
        }

        /* the common case first: the first parent has the very same file,
         * so every open line moves on unchanged -- no text read at all */
        if (nd->nparents > 0) {
            VcsOid mine, theirs;
            long pi = table_find(&t, &nd->parents[0]);
            if (pi >= 0 && vcs_commit_find_file(&repo->store, &nd->oid, path, &mine) == 1
                && vcs_commit_find_file(&repo->store, &nd->parents[0], path, &theirs) == 1
                && vcs_oid_equal(&mine, &theirs)) {
                Node *pn = &t.items[pi];
                for (k = 0; k < nd->nopen; k++)
                    if (!open_push(pn, nd->open[k].final, nd->open[k].line)) goto done;
                free(nd->open);
                nd->open = NULL;
                nd->nopen = nd->capopen = 0;
                continue;
            }
        }

        if (!version_load(&repo->store, &nd->oid, path, &cv)) goto done;
        passed = (char *)calloc((size_t)nd->nopen, 1);
        if (!passed) goto done;

        for (p = 0; p < nd->nparents && cv.found; p++) {
            long pi = table_find(&t, &nd->parents[p]);
            Node *pn;
            if (pi < 0) continue;
            pn = &t.items[pi];
            {
                VcsOid pblob;
                if (vcs_commit_find_file(&repo->store, &pn->oid, path, &pblob) == 1
                    && vcs_oid_equal(&pblob, &cv.blob)) {
                    /* unchanged in this parent: every open line moves on as is */
                    for (k = 0; k < nd->nopen; k++)
                        if (!passed[k]) {
                            if (!open_push(pn, nd->open[k].final, nd->open[k].line)) goto done;
                            passed[k] = 1;
                        }
                    continue;
                }
            }
            {
                Version pv;
                VcsDiffScript script;
                int r;
                if (!version_load(&repo->store, &pn->oid, path, &pv)) { version_free(&pv); goto done; }
                if (!pv.found) { version_free(&pv); continue; }
                memset(&script, 0, sizeof(script));
                map = (long *)malloc(sizeof(long) * (size_t)(cv.lines.n ? cv.lines.n : 1));
                if (!map || !vcs_diff_lines(&pv.lines, &cv.lines, &script)) {
                    version_free(&pv); vcs_diff_script_free(&script); goto done;
                }
                for (k = 0; k < cv.lines.n; k++) map[k] = -1;
                for (r = 0; r < script.n; r++) {
                    const VcsDiffRun *run = &script.items[r];
                    long j;
                    if (run->op != ' ') continue;
                    for (j = 0; j < run->n; j++) map[run->b + j] = run->a + j;
                }
                for (k = 0; k < nd->nopen; k++) {
                    long line = nd->open[k].line;
                    if (passed[k] || line >= cv.lines.n || map[line] < 0) continue;
                    if (!open_push(pn, nd->open[k].final, map[line])) {
                        version_free(&pv); vcs_diff_script_free(&script); goto done;
                    }
                    passed[k] = 1;
                }
                free(map);
                map = NULL;
                vcs_diff_script_free(&script);
                version_free(&pv);
            }
        }

        /* what no parent has unchanged was changed here */
        for (k = 0; k < nd->nopen; k++)
            if (!passed[k]) {
                out->blame[nd->open[k].final].commit = nd->oid;
                out->blame[nd->open[k].final].orig_line = nd->open[k].line + 1;
                open_total--;
            }
        free(passed);
        passed = NULL;
        free(nd->open);
        nd->open = NULL;
        nd->nopen = nd->capopen = 0;
        version_free(&cv);
    }
    ok = 1;

done:
    free(map);
    free(passed);
    free(order);
    version_free(&cv);
    table_free(&t);
    return ok;
}

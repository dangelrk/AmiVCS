/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Ronny Krueger
 */
/*
 * remote.c -- see remote.h. Talks to server/api.php exclusively
 * via libcloudhttp's generic http_request() -- never cmd.c, which is
 * AmiCloud's own server contract (module-encapsulation rule).
 *
 * Type inference note: get-object's response is raw payload bytes only,
 * no type marker (the server's X-Amivcs-Type header exists for humans
 * curling the endpoint, but http.h's HttpResponse has no general header
 * access -- see http.h). This client never actually needs it: every
 * fetch happens while walking a graph whose shape it already knows --
 * a ref always points at a commit, a commit's tree field is always a
 * tree, a tree entry's is_dir flag says blob or tree -- so the expected
 * type is always known from context before the request is even made.
 */
#include "vcsconfig.h"
#include "remote.h"
#include "merge.h"
#include "mergestate.h"
#include "treeutil.h"
#include "oidset.h"
#include "localfs.h"
#include "vcsname.h"
#include "http.h"
#include "parson.h"
#include "md5.h"
#include "progress.h"
#include "ui_hooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Git-flavoured live progress line: "\rLabel: N" (total unknown, e.g.
 * pull/clone's on-demand fetch walk, whose full size isn't known ahead
 * of time -- the server is dumb and has no "object count" endpoint) or
 * "\rLabel: nn% (done/total)" when total is known upfront (push's
 * local-only object-graph walk always knows n before any network call).
 * Gated by ac_console_progress (progress.h) exactly like every other
 * console progress output in this tree, so a future GUI frontend can
 * suppress it and render its own widget instead. final appends ", done.\n". */
void (*vcs_progress_hook)(const char *label, long done, long total, int final) = NULL;

static void progress_line(const char *label, long done, long total, int final)
{
    if (vcs_progress_hook) { vcs_progress_hook(label, done, total, final); return; }
    if (!ac_console_progress) return;
    if (total > 0) {
        long pct = (done * 100) / total;
        printf("\r%s: %3ld%% (%ld/%ld)", label, pct, done, total);
    } else {
        printf("\r%s: %ld", label, done);
    }
    if (final) printf(", done.\n");
    fflush(stdout);
}

/* OIDs per action=has query. Each costs 33 characters in the URL; at 100
 * the query (~3.4 KB) overran the 2048-byte URL buffers (AC_MAX_URL) --
 * cut short on PC, and on the Amiga every push with more than ~55
 * objects failed with "request header too large". 50 stays below 2 KB
 * including server URL and a 128-character repository name. */
#define HAS_BATCH 50

/* The remote's URL and credentials live in .amivcs/config (vcsconfig.h);
 * callers resolve them before calling in here. */

/* ------------------------------------------------------------------ */
/* HTTP + JSON plumbing.                                                 */

static void build_url(const AcConfig *cfg, char *out, size_t sz, const char *query)
{
    snprintf(out, sz, "%s/api.php?%s", cfg->server, query);
}

static void build_auth(const AcConfig *cfg, char *out, size_t sz)
{
    snprintf(out, sz, "%s:%s", cfg->username, cfg->password);
    /* Every request builds its credentials here first -- the one spot
     * that sees the config right before talking to the server. */
    http_set_timeout(cfg->timeout);
}

/* One request, repeated up to REQUEST_TRIES times while it fails at the
 * transport level (no response, or a body that broke off -- status 0)
 * and retry is allowed. Over a modem a single dropped connection among
 * the thousands of requests of a clone is to be expected; the HTTP layer
 * already fails only after its idle timeout, so no extra pause here.
 * Never repeated: a Ctrl-C/cancel, and requests whose repetition could
 * do harm -- update-ref is a compare-and-swap that would report a false
 * conflict if the first attempt went through but its answer got lost.
 * Every other API action is idempotent (objects are content-addressed). */
#define REQUEST_TRIES 3

/* 1 if the last api_request() ended because the progress hook said stop
 * (a GUI's Cancel button) -- callers report that as "cancelled", not as
 * a broken connection. */
static int g_request_aborted = 0;

/* 1 if the last request was answered 401: wrong or missing credentials. */
static int g_auth_failed = 0;

int vcs_remote_auth_failed(void) { return g_auth_failed; }

static HttpResponse *api_request(const AcConfig *cfg, const char *method, const char *query,
                                 const void *data, long len, int retry)
{
    char url[2048], auth[256];
    HttpResponse *resp = NULL;
    int attempt;

    build_url(cfg, url, sizeof(url), query);
    build_auth(cfg, auth, sizeof(auth));
    g_request_aborted = 0;
    g_auth_failed = 0;

    for (attempt = 0; attempt < (retry ? REQUEST_TRIES : 1); attempt++) {
        http_response_free(resp);
        resp = http_request(method, url, auth, (const char *)data, len, cfg->verify_ssl);
        if (resp && (resp->status_code != 0 || resp->aborted)) break;
        if (ui_break_pending()) break;
#ifdef PLATFORM_AMIGA
        if (http_clock_wrong) break;   /* fails the same way until it is set */
#endif
        if (retry && attempt + 1 < REQUEST_TRIES)
            ui_notify(UI_WARN, "amivcs: network error, retrying (%d/%d)", attempt + 2, REQUEST_TRIES);
    }
    if (resp && (resp->status_code == 0 || resp->aborted)) {
        g_request_aborted = resp->aborted;
        if (!resp->aborted) ui_notify(UI_ERROR, "amivcs: network error");
        http_response_free(resp);
        return NULL;
    }
    if (!resp) ui_notify(UI_ERROR, "amivcs: network error");
    if (resp && resp->status_code == 401) g_auth_failed = 1;
    return resp;
}

static int json_is_ok(JSON_Object *obj)
{
    const char *s = json_object_get_string(obj, "status");
    return s && strcmp(s, "ok") == 0;
}

/* Percent-encodes s for a query value (RFC 3986 unreserved stay, '/'
 * too); out is cut at a whole escape. */
static void query_escape(const char *s, char *out, size_t outsz)
{
    static const char hexd[] = "0123456789ABCDEF";
    size_t o = 0;

    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
            || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
            if (o + 1 >= outsz) break;
            out[o++] = (char)c;
        } else {
            if (o + 3 >= outsz) break;
            out[o++] = '%';
            out[o++] = hexd[c >> 4];
            out[o++] = hexd[c & 15];
        }
    }
    if (outsz) out[o] = '\0';
}

static void report_json_error(JSON_Object *obj, const char *fallback)
{
    const char *msg = json_object_get_string(obj, "message");
    /* the server's text is UTF-8 and may quote a branch name */
    ui_notify(UI_ERROR, "amivcs: %s", msg ? vcs_shown(msg) : fallback);
}

/* GET query, parse the JSON body. *out_val must be freed with
 * json_value_free() by the caller on success. Returns 1 on success
 * (regardless of the JSON envelope's own status -- callers check
 * json_is_ok() themselves), 0 on a transport/parse failure. retry: see
 * api_request(). */
static int api_get_json(const AcConfig *cfg, const char *query, JSON_Value **out_val, JSON_Object **out_obj,
                        int retry)
{
    HttpResponse *resp;
    JSON_Value *val;

    resp = api_request(cfg, "GET", query, NULL, 0, retry);
    if (!resp) return 0;

    val = resp->body ? json_parse_string(resp->body) : NULL;
    http_response_free(resp);
    if (!val) { ui_notify(UI_ERROR, "amivcs: malformed server response"); return 0; }

    *out_obj = json_value_get_object(val);
    if (!*out_obj) { json_value_free(val); ui_notify(UI_ERROR, "amivcs: malformed server response"); return 0; }
    *out_val = val;
    return 1;
}

/* POST upload_data, parse the JSON body -- same contract as api_get_json();
 * the only POST is put-object, which is idempotent, so always retried. */
static int api_post_json(const AcConfig *cfg, const char *query, const void *data, long len,
                         JSON_Value **out_val, JSON_Object **out_obj)
{
    HttpResponse *resp;
    JSON_Value *val;

    resp = api_request(cfg, "POST", query, data, len, 1);
    if (!resp) return 0;

    val = resp->body ? json_parse_string(resp->body) : NULL;
    http_response_free(resp);
    if (!val) { ui_notify(UI_ERROR, "amivcs: malformed server response"); return 0; }

    *out_obj = json_value_get_object(val);
    if (!*out_obj) { json_value_free(val); ui_notify(UI_ERROR, "amivcs: malformed server response"); return 0; }
    *out_val = val;
    return 1;
}

/* GET, expecting a raw object payload (get-object) rather than JSON.
 * *out_data is malloc'd (via http.h's HttpResponse -- copied out before
 * freeing it), caller frees. Returns 1 on success, 0 on transport error
 * or a non-2xx status (the body would be a JSON error envelope instead,
 * which this doesn't try to parse -- callers only use this once they
 * already know the object should exist, e.g. right after action=has). */
static int api_get_raw(const AcConfig *cfg, const char *query, void **out_data, long *out_len)
{
    HttpResponse *resp;

    resp = api_request(cfg, "GET", query, NULL, 0, 1);
    if (!resp) return 0;
    if (resp->status_code < 200 || resp->status_code >= 300 || !resp->body) {
        ui_notify(UI_ERROR, "amivcs: object fetch failed (HTTP %d)", resp->status_code);
        http_response_free(resp);
        return 0;
    }

    *out_data = malloc(resp->body_len ? (size_t)resp->body_len : 1);
    if (!*out_data) { http_response_free(resp); return 0; }
    memcpy(*out_data, resp->body, (size_t)resp->body_len);
    *out_len = resp->body_len;
    http_response_free(resp);
    return 1;
}

/* ------------------------------------------------------------------ */

int vcs_remote_create_repo(const AcConfig *cfg, const char *repo_name)
{
    char query[300];
    JSON_Value *val;
    JSON_Object *obj;
    int ok;

    snprintf(query, sizeof(query), "action=create-repo&repo=%s", repo_name);
    if (!api_get_json(cfg, query, &val, &obj, 0)) return 0;
    ok = json_is_ok(obj);
    if (!ok) report_json_error(obj, "create-repo failed");
    json_value_free(val);
    return ok;
}

/* missing (may be NULL): set to 1, without an error message, if the
 * server has no such repository (code 404) -- a push creates it then. */
/* The server's refs. with_tags == 0: the branches only (refs/heads/);
 * with_tags != 0: the tags only (refs/tags/, asked for with tags=1 -- a
 * server older than 0.13 ignores that and sends branches, which the
 * filter below drops: "no tags"). Filtered here as well, so a server bug
 * can never turn a tag into a branch on this side. */
static int fetch_remote_refs(const AcConfig *cfg, const char *repo_name, VcsRefList *out, int *missing,
                             int with_tags)
{
    char query[300];
    JSON_Value *val;
    JSON_Object *obj;
    JSON_Array *arr;
    size_t i, n;

    out->items = NULL;
    out->n = out->cap = 0;

    snprintf(query, sizeof(query), "action=refs&repo=%s%s", repo_name, with_tags ? "&tags=1" : "");
    if (!api_get_json(cfg, query, &val, &obj, 1)) return 0;
    if (missing) *missing = 0;
    if (!json_is_ok(obj)) {
        if (missing && AC_DTOL(json_object_get_number(obj, "code")) == 404) *missing = 1;
        else report_json_error(obj, "refs request failed");
        json_value_free(val);
        return 0;
    }

    arr = json_object_get_array(obj, "refs");
    n = arr ? json_array_get_count(arr) : 0;
    for (i = 0; i < n; i++) {
        JSON_Object *e = json_array_get_object(arr, i);
        const char *name = e ? json_object_get_string(e, "name") : NULL;
        const char *oidhex = e ? json_object_get_string(e, "oid") : NULL;
        VcsOid oid;
        if (!name || !oidhex || !vcs_oid_from_hex(oidhex, &oid)) continue;
        vcs_refs_upsert(out, name, &oid);
    }
    json_value_free(val);
    vcs_refs_keep_prefix(out, with_tags ? VCS_TAG_PREFIX : VCS_REF_PREFIX);
    return 1;
}

/* Fetches root (of known type -- see the file header note) and everything
 * reachable from it that isn't present locally yet. Walks the graph with
 * an explicit work stack instead of recursion: the walk follows parent
 * links, so a recursive version went one stack frame deeper per commit
 * of linear history -- about a hundred commits overran the Amiga's
 * 64 KB stack (vbcc does no stack checking, so that crashed). visited
 * avoids re-walking shared subtrees/history. Objects already present
 * locally are still walked: an interrupted clone/pull stores an object
 * before its children, so a local commit doesn't mean a complete one.
 * *fetched is bumped once per actual network fetch and drives the live
 * "Receiving objects: N" progress line -- there's no upfront total
 * here (the dumb server has no "how many objects total" endpoint), so
 * this is a running count, not a percentage.
 *
 * *cancelled is set the moment ui_progress() returns 0 -- a GUI
 * frontend's cancel button, or Ctrl-C in the CLI. Same pattern as
 * core/common/panel.c's CopyCtx.cancelled. */
typedef struct {
    VcsOid     oid;
    VcsObjType type;
} FetchItem;

typedef struct {
    FetchItem *items;
    int        n, cap;
} FetchStack;

static int fetch_push(FetchStack *st, const VcsOid *oid, VcsObjType type)
{
    if (vcs_oid_is_zero(oid)) return 1;
    if (st->n == st->cap) {
        int ncap = st->cap ? st->cap * 2 : 64;
        FetchItem *ni = (FetchItem *)realloc(st->items, (size_t)ncap * sizeof(FetchItem));
        if (!ni) { ui_notify(UI_ERROR, "amivcs: out of memory"); return 0; }
        st->items = ni;
        st->cap = ncap;
    }
    st->items[st->n].oid = *oid;
    st->items[st->n].type = type;
    st->n++;
    return 1;
}

static int fetch_objects(VcsRepo *repo, const AcConfig *cfg, const char *repo_name,
                         const VcsOid *root, VcsObjType root_type, VcsOidSet *visited,
                         long *fetched, int *cancelled)
{
    FetchStack st;
    int ok;

    st.items = NULL;
    st.n = st.cap = 0;
    ok = fetch_push(&st, root, root_type);

    while (ok && st.n > 0) {
        FetchItem it = st.items[--st.n];
        void *data;
        long len;

        if (*cancelled) { ok = 0; break; }
        if (vcs_oidset_contains(visited, &it.oid)) continue;
        vcs_oidset_add(visited, &it.oid);

        if (vcsobjstore_exists(&repo->store, &it.oid)) {
            VcsObjType type;
            if (!vcsobjstore_read(&repo->store, &it.oid, &type, &data, &len)) { ok = 0; break; }
        } else {
            char hex[VCS_OID_HEX], query[300];
            VcsOid got_oid, stored_oid;
            char hex_check[VCS_OID_HEX];

            vcs_oid_to_hex(&it.oid, hex);
            snprintf(query, sizeof(query), "action=get-object&repo=%s&oid=%s", repo_name, hex);
            if (!api_get_raw(cfg, query, &data, &len)) {
                if (g_request_aborted || ui_break_pending()) *cancelled = 1;
                ok = 0;
                break;
            }

            md5_buffer_hex(data, (size_t)len, hex_check);
            if (!vcs_oid_from_hex(hex_check, &got_oid) || !vcs_oid_equal(&got_oid, &it.oid)) {
                ui_notify(UI_ERROR, "amivcs: fetched object %s doesn't match its content (corrupt transfer?)", hex);
                free(data);
                ok = 0;
                break;
            }
            if (!vcsobjstore_write(&repo->store, it.type, data, len, &stored_oid)) { free(data); ok = 0; break; }

            (*fetched)++;
            progress_line("Receiving objects", *fetched, 0, 0);
            if (!ui_progress(*fetched, -1, "Receiving objects")) { *cancelled = 1; free(data); ok = 0; break; }
        }

        switch (it.type) {
        case VCS_OBJ_COMMIT: {
            VcsCommit c;
            int i;
            vcs_commit_init(&c);
            if (vcs_commit_decode(data, len, &c)) {
                /* Pushed last = walked first: the tree before history. */
                for (i = c.nparents - 1; ok && i >= 0; i--)
                    ok = fetch_push(&st, &c.parents[i], VCS_OBJ_COMMIT);
                if (ok) ok = fetch_push(&st, &c.tree, VCS_OBJ_TREE);
            }
            vcs_commit_free(&c);
            break;
        }
        case VCS_OBJ_TREE: {
            VcsTree tree;
            int i;
            vcs_tree_init(&tree);
            if (vcs_tree_decode(data, len, &tree)) {
                for (i = tree.n - 1; ok && i >= 0; i--)
                    ok = fetch_push(&st, &tree.items[i].oid,
                                    tree.items[i].is_dir ? VCS_OBJ_TREE : VCS_OBJ_BLOB);
            }
            vcs_tree_free(&tree);
            break;
        }
        case VCS_OBJ_BLOB:
            break;
        }
        free(data);
    }

    free(st.items);
    return ok;
}

/* <amivcs_dir>/clone-pending holds the repository name while a clone is
 * still fetching. If the clone breaks off (modem line dropped, Ctrl-C),
 * running the same clone again finds it and resumes -- every object
 * already fetched stays, fetch_objects() only loads what's missing --
 * instead of failing with "already an AMIVCS repository". */
#define CLONE_PENDING_FILE "clone-pending"

static int clone_pending(const char *amivcs_dir, const char *repo_name)
{
    char path[1024], line[300];
    FILE *fp;
    int match = 0;

    localfs_join(path, sizeof(path), amivcs_dir, CLONE_PENDING_FILE);
    fp = fopen(path, "r");
    if (!fp) return 0;
    if (fgets(line, sizeof(line), fp)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        match = strcmp(line, repo_name) == 0;
    }
    fclose(fp);
    return match;
}

static void set_clone_pending(const char *amivcs_dir, const char *repo_name)
{
    char path[1024];
    FILE *fp;

    localfs_join(path, sizeof(path), amivcs_dir, CLONE_PENDING_FILE);
    if (!repo_name) { remove(path); return; }
    fp = fopen(path, "w");
    if (!fp) return;
    fprintf(fp, "%s\n", repo_name);
    fclose(fp);
}

/* Removes a local directory tree (the .amivcs of a clone that cannot be
 * checked out here). Names are read first, then deleted: deleting while
 * ExNext() walks a directory is not safe on the Amiga. */
static void remove_tree(const char *path)
{
    LocalDir *d = localfs_opendir(path);
    if (d) {
        LocalDirEntry e;
        char **names = NULL;
        int *dirs = NULL, n = 0, cap = 0, i;
        while (localfs_readdir(d, &e)) {
            if (n == cap) {
                int nc = cap ? cap * 2 : 64;
                char **t = (char **)realloc(names, sizeof(char *) * (size_t)nc);
                int *u;
                if (!t) break;
                names = t;
                u = (int *)realloc(dirs, sizeof(int) * (size_t)nc);
                if (!u) break;
                dirs = u; cap = nc;
            }
            if (!(names[n] = (char *)malloc(strlen(e.name) + 1))) break;
            strcpy(names[n], e.name);
            dirs[n++] = e.is_dir;
        }
        localfs_closedir(d);
        for (i = 0; i < n; i++) {
            char child[1024];
            localfs_join(child, sizeof(child), path, names[i]);
            if (dirs[i]) remove_tree(child); else localfs_remove(child);
            free(names[i]);
        }
        free(names);
        free(dirs);
    }
    localfs_remove(path);
}

/* A fresh clone remembers where it came from and as whom (not the
 * password -- that is the caller's choice, see vcsconfig.h). */
static void remember_remote(const char *amivcs_dir, const AcConfig *cfg, const char *repo_name)
{
    char url[AC_MAX_URL + 256];
    snprintf(url, sizeof(url), "%s/%s", cfg->server, repo_name);
    vcs_repo_config_set(amivcs_dir, "remote", url);
    if (cfg->username[0]) vcs_repo_config_set(amivcs_dir, "user", cfg->username);
}

int vcs_remote_clone(const AcConfig *cfg, const char *repo_name, const char *local_dir)
{
    VcsRefList remote_refs;
    VcsRepo repo;
    VcsOidSet visited;
    long fetched = 0;
    int cancelled = 0;
    int i, main_idx = -1;
    int initialized;
    int existed = localfs_exists(local_dir);

    if (!localfs_mkdir_p(local_dir)) {
        ui_notify(UI_ERROR, "amivcs: cannot create '%s'", local_dir);
        return 0;
    }
    {
        /* vcs_repo_init() writes a default .amivcsignore; in a clone the
         * repository brings its own, and the checkout would refuse to
         * overwrite the untracked default one. */
        char ignore_path[1024];
        int had_ignore;
        localfs_join(ignore_path, sizeof(ignore_path), local_dir, VCS_IGNORE_FILE);
        had_ignore = localfs_exists(ignore_path);
        initialized = vcs_repo_init(local_dir);
        if (initialized && !had_ignore) localfs_remove(ignore_path);
    }
    if (!initialized) {
        if (!vcs_repo_open(&repo, local_dir) || !clone_pending(repo.amivcs_dir, repo_name)) {
            ui_notify(UI_ERROR, "amivcs: '%s' is already an AMIVCS repository", local_dir);
            return 0;
        }
        ui_notify(UI_INFO, "Resuming interrupted clone of '%s'.", repo_name);
    } else {
        if (!vcs_repo_open(&repo, local_dir)) return 0;
        set_clone_pending(repo.amivcs_dir, repo_name);
    }

    if (!fetch_remote_refs(cfg, repo_name, &remote_refs, NULL, 0)) return 0;
    if (remote_refs.n == 0) {
        ui_notify(UI_INFO, "Cloned empty repository '%s'.", repo_name);
        vcs_refs_free(&remote_refs);
        remember_remote(repo.amivcs_dir, cfg, repo_name);
        set_clone_pending(repo.amivcs_dir, NULL);
        return 1;
    }

    vcs_oidset_init(&visited);
    for (i = 0; i < remote_refs.n; i++) {
        if (strcmp(remote_refs.items[i].name, VCS_REF_PREFIX "main") == 0) main_idx = i;
        if (!fetch_objects(&repo, cfg, repo_name, &remote_refs.items[i].oid, VCS_OBJ_COMMIT, &visited, &fetched, &cancelled)) {
            vcs_oidset_free(&visited);
            vcs_refs_free(&remote_refs);
            ui_notify(UI_WARN, "amivcs: clone %s -- run the same clone again to resume",
                      cancelled ? "cancelled" : "interrupted");
            return 0;
        }
    }
    vcs_oidset_free(&visited);
    if (fetched > 0) progress_line("Receiving objects", fetched, 0, 1);

    {
        VcsRefList local_refs;
        vcs_refs_load(repo.amivcs_dir, &local_refs);
        for (i = 0; i < remote_refs.n; i++) {
            vcs_refs_upsert(&local_refs, remote_refs.items[i].name, &remote_refs.items[i].oid);
        }
        vcs_refs_save(repo.amivcs_dir, &local_refs);
        vcs_refs_free(&local_refs);
    }

    if (main_idx < 0) main_idx = 0; /* no "main" -- fall back to whatever the server listed first */

    {
        const char *checkout_branch = remote_refs.items[main_idx].name + strlen(VCS_REF_PREFIX);
        VcsOid tree_oid;

        if (!vcs_commit_tree(&repo.store, &remote_refs.items[main_idx].oid, &tree_oid)) { vcs_refs_free(&remote_refs); return 0; }
        {
            /* Two names that would be one file here (case, umlauts, a
             * character this codeset lacks): the checkout refuses before
             * writing anything, and a resumed clone would refuse again.
             * Undo the clone instead of leaving a repository without
             * files behind. */
            VcsFlatList flat;
            int unique, fits;
            vcs_flat_init(&flat);
            if (!vcs_flatten_committed_tree(&repo.store, &tree_oid, "", &flat)) {
                vcs_flat_free(&flat);
                vcs_refs_free(&remote_refs);
                return 0;
            }
            vcs_names_begin_flat(&repo, &flat, NULL);
            unique = vcs_names_unique_flat(&flat, NULL);
            fits = unique && vcs_names_fit_flat(repo.root, &flat);
            vcs_flat_free(&flat);
            if (!unique || !fits) {
                remove_tree(repo.amivcs_dir);
                if (!existed) localfs_remove(local_dir);
                if (!unique)
                    ui_notify(UI_ERROR, "amivcs: clone of '%s' undone -- rename one of the two "
                              "on a system that can tell them apart, push, and clone again",
                              vcs_shown(repo_name));
                else
                    ui_notify(UI_ERROR, "amivcs: clone of '%s' undone", vcs_shown(repo_name));
                vcs_refs_free(&remote_refs);
                return 0;
            }
        }
        if (!vcs_repo_materialize_tree(&repo, &tree_oid)) { vcs_refs_free(&remote_refs); return 0; }
        vcs_head_set_branch(repo.amivcs_dir, checkout_branch);
        ui_notify(UI_INFO, "Cloned '%s' into %s, checked out '%s'.", repo_name, local_dir, vcs_shown(checkout_branch));
    }

    remember_remote(repo.amivcs_dir, cfg, repo_name);
    set_clone_pending(repo.amivcs_dir, NULL);
    vcs_refs_free(&remote_refs);
    vcs_remote_fetch_tags(&repo, cfg, repo_name);   /* a failure only warns: the clone is complete */
    return 1;
}

/* Creates repo_name on the server if it doesn't exist yet -- called only
 * when the caller explicitly named a repo (first-time push linking a
 * local repo to a new server-side one). Tolerates 409 (already exists,
 * e.g. re-linking or a second push after the first created it); any
 * other failure is fatal. */
static int ensure_repo_exists(const AcConfig *cfg, const char *repo_name)
{
    char query[300];
    JSON_Value *val;
    JSON_Object *obj;
    int ok;

    snprintf(query, sizeof(query), "action=create-repo&repo=%s", repo_name);
    if (!api_get_json(cfg, query, &val, &obj, 1)) return 0;
    ok = json_is_ok(obj) || AC_DTOL(json_object_get_number(obj, "code")) == 409;
    if (!ok) report_json_error(obj, "create-repo failed");
    json_value_free(val);
    return ok;
}

/* True if ancestor is at or before descendant in commit history (a BFS
 * over parent links, exactly like merge.c's collect_ancestors -- kept as
 * its own small copy rather than shared, since merge.c's version returns
 * a whole ancestor set and this only needs a yes/no answer without
 * building one). vcs_oid_is_zero(ancestor) is vacuously true (an empty
 * branch predates everything). */
static int is_ancestor_or_equal(const VcsObjStore *store, const VcsOid *ancestor, const VcsOid *descendant)
{
    VcsOidSet queue, seen;
    int qi = 0, found;

    if (vcs_oid_is_zero(ancestor) || vcs_oid_equal(ancestor, descendant)) return 1;

    vcs_oidset_init(&queue);
    vcs_oidset_init(&seen);
    vcs_oidset_add(&queue, descendant);
    found = 0;

    while (qi < queue.n && !found) {
        VcsOid cur = queue.items[qi++];
        VcsObjType type;
        void *data;
        long len;

        if (vcs_oidset_contains(&seen, &cur)) continue;
        vcs_oidset_add(&seen, &cur);
        if (vcs_oid_equal(&cur, ancestor)) { found = 1; break; }

        if (vcsobjstore_read(store, &cur, &type, &data, &len)) {
            VcsCommit c;
            int j;
            vcs_commit_init(&c);
            if (type == VCS_OBJ_COMMIT && vcs_commit_decode(data, len, &c)) {
                for (j = 0; j < c.nparents; j++) vcs_oidset_add(&queue, &c.parents[j]);
            }
            free(data);
            vcs_commit_free(&c);
        }
    }
    vcs_oidset_free(&queue);
    vcs_oidset_free(&seen);
    return found;
}

/* Uploads every object reachable from start that the server does not
 * have yet (action=has, then put-object): the object part of a push,
 * shared by the branch push and push --tags. Returns 1 on success, 0 on
 * an error or a cancel (already reported). */
static int upload_reachable(VcsRepo *repo, const AcConfig *cfg, const char *resolved_name, const VcsOid *start)
{
    VcsOidSet reachable;
    VcsOid *oids = NULL;
    VcsObjType *types = NULL;
    int i, n = 0;
    char *have_flags = NULL;

    /* Collect every object reachable from local_commit (full history --
     * v1 doesn't track "already pushed up to here", it just asks the
     * server via action=has and skips what it already reports having). */
    vcs_oidset_init(&reachable);
    {
        VcsOidSet queue;
        int qi = 0;
        vcs_oidset_init(&queue);
        vcs_oidset_add(&queue, start);

        while (qi < queue.n) {
            VcsOid cur = queue.items[qi++];
            VcsObjType type;
            void *data;
            long len;

            if (vcs_oidset_contains(&reachable, &cur)) continue;
            if (!vcsobjstore_read(&repo->store, &cur, &type, &data, &len)) { vcs_oidset_free(&queue); vcs_oidset_free(&reachable); return 0; }
            vcs_oidset_add(&reachable, &cur);

            if (type == VCS_OBJ_COMMIT) {
                VcsCommit c;
                int j;
                vcs_commit_init(&c);
                if (vcs_commit_decode(data, len, &c)) {
                    vcs_oidset_add(&queue, &c.tree);
                    for (j = 0; j < c.nparents; j++) vcs_oidset_add(&queue, &c.parents[j]);
                }
                vcs_commit_free(&c);
            } else if (type == VCS_OBJ_TREE) {
                VcsTree tree;
                int j;
                vcs_tree_init(&tree);
                if (vcs_tree_decode(data, len, &tree)) {
                    for (j = 0; j < tree.n; j++) vcs_oidset_add(&queue, &tree.items[j].oid);
                }
                vcs_tree_free(&tree);
            }
            free(data);
        }
        vcs_oidset_free(&queue);
    }

    n = reachable.n;
    oids = reachable.items; /* borrow -- freed via vcs_oidset_free below */
    progress_line("Counting objects", n, 0, 1);
    types = (VcsObjType *)malloc(sizeof(VcsObjType) * (size_t)(n ? n : 1));
    have_flags = (char *)calloc((size_t)(n ? n : 1), 1);
    if (!types || !have_flags) { free(types); free(have_flags); vcs_oidset_free(&reachable); return 0; }

    for (i = 0; i < n; i++) {
        VcsObjType type;
        void *data;
        long len;
        if (!vcsobjstore_read(&repo->store, &oids[i], &type, &data, &len)) { free(types); free(have_flags); vcs_oidset_free(&reachable); return 0; }
        types[i] = type;
        free(data);
    }

    /* action=has negotiation, batched to keep query strings short. */
    for (i = 0; i < n; i += HAS_BATCH) {
        int batch_n = (n - i) > HAS_BATCH ? HAS_BATCH : (n - i);
        char query[64 + HAS_BATCH * 34];
        int pos, j;
        JSON_Value *val;
        JSON_Object *obj;

        pos = snprintf(query, sizeof(query), "action=has&repo=%s&oids=", resolved_name);
        for (j = 0; j < batch_n; j++) {
            char hex[VCS_OID_HEX];
            vcs_oid_to_hex(&oids[i + j], hex);
            pos += snprintf(query + pos, sizeof(query) - (size_t)pos, "%s%s", j ? "," : "", hex);
        }

        if (!api_get_json(cfg, query, &val, &obj, 1)) { free(types); free(have_flags); vcs_oidset_free(&reachable); return 0; }
        if (!json_is_ok(obj)) { report_json_error(obj, "has request failed"); json_value_free(val); free(types); free(have_flags); vcs_oidset_free(&reachable); return 0; }

        {
            JSON_Array *arr = json_object_get_array(obj, "have");
            size_t hn = arr ? json_array_get_count(arr) : 0, hi;
            for (hi = 0; hi < hn; hi++) {
                const char *hex = json_array_get_string(arr, hi);
                VcsOid have_oid;
                if (hex && vcs_oid_from_hex(hex, &have_oid)) {
                    int j2;
                    for (j2 = 0; j2 < batch_n; j2++) {
                        if (vcs_oid_equal(&oids[i + j2], &have_oid)) { have_flags[i + j2] = 1; break; }
                    }
                }
            }
        }
        progress_line("Checking objects", i + batch_n, n, i + batch_n >= n);
        json_value_free(val);

        if (!ui_progress(i + batch_n, n, "Checking objects")) {
            free(types); free(have_flags); vcs_oidset_free(&reachable);
            ui_notify(UI_WARN, "amivcs: push cancelled");
            return 0;
        }
    }

    /* Upload everything the server reported missing. */
    {
        long to_upload = 0, uploaded = 0;
        for (i = 0; i < n; i++) if (!have_flags[i]) to_upload++;

        for (i = 0; i < n; i++) {
            VcsObjType type;
            void *data;
            long len;
            char hex[VCS_OID_HEX], query[300];
            JSON_Value *val;
            JSON_Object *obj;

            if (have_flags[i]) continue;

            if (!vcsobjstore_read(&repo->store, &oids[i], &type, &data, &len)) { free(types); free(have_flags); vcs_oidset_free(&reachable); return 0; }
            vcs_oid_to_hex(&oids[i], hex);
            snprintf(query, sizeof(query), "action=put-object&repo=%s&oid=%s&type=%d", resolved_name, hex, (int)type);

            if (!api_post_json(cfg, query, data, len, &val, &obj)) { free(data); free(types); free(have_flags); vcs_oidset_free(&reachable); return 0; }
            if (!json_is_ok(obj)) {
                report_json_error(obj, "put-object failed");
                json_value_free(val); free(data); free(types); free(have_flags); vcs_oidset_free(&reachable);
                return 0;
            }
            json_value_free(val);
            free(data);

            uploaded++;
            progress_line("Writing objects", uploaded, to_upload, uploaded >= to_upload);

            if (!ui_progress(uploaded, to_upload, "Writing objects")) {
                free(types); free(have_flags); vcs_oidset_free(&reachable);
                ui_notify(UI_WARN, "amivcs: push cancelled");
                return 0;
            }
        }
    }

    free(types);
    free(have_flags);
    vcs_oidset_free(&reachable); /* also frees oids, which aliased reachable.items */
    return 1;
}

int vcs_remote_push(VcsRepo *repo, const AcConfig *cfg, const char *repo_name, int create)
{
    const char *resolved_name = repo_name;
    VcsHead head;
    VcsOid local_commit;
    VcsRefList remote_refs;
    char fullname[192];
    char remote_old_hex[VCS_OID_HEX];

    if (!repo_name || !repo_name[0]) { ui_notify(UI_ERROR, "amivcs: no remote repository"); return 0; }
    if (create && !ensure_repo_exists(cfg, resolved_name)) return 0;

    if (!vcs_head_load(repo->amivcs_dir, &head)) return 0;
    if (head.detached) { ui_notify(UI_ERROR, "amivcs: HEAD is detached -- switch to a branch first"); return 0; }
    if (!vcs_head_resolve(repo->amivcs_dir, &local_commit)) return 0;
    if (vcs_oid_is_zero(&local_commit)) { ui_notify(UI_ERROR, "amivcs: nothing to push -- no commits yet"); return 0; }

    /* Fast-forward safety check -- MUST happen here, client-side: the
     * server's update-ref is a plain compare-and-swap on the ref's
     * current value (see server/includes/RefStore.php), it has no
     * concept of commit ancestry at all (ADR 09: the server carries no
     * VCS logic whatsoever). Nothing server-side would ever catch a
     * diverged push -- skipping this check would let a push silently
     * overwrite someone else's commits instead of being refused. */
    snprintf(fullname, sizeof(fullname), "%s%s", VCS_REF_PREFIX, head.branch);
    {
        int missing = 0;
        if (!fetch_remote_refs(cfg, resolved_name, &remote_refs, &missing, 0)) {
            /* a remote URL set beforehand (amivcs remote, AmiVCSConfig)
             * whose repository does not exist yet: create it, like a push
             * with the URL would */
            if (!missing || create) {
                if (missing) ui_notify(UI_ERROR, "amivcs: No such repository");
                return 0;
            }
            if (!ensure_repo_exists(cfg, resolved_name)) return 0;
            ui_notify(UI_INFO, "amivcs: created %s on the server", resolved_name);
            if (!fetch_remote_refs(cfg, resolved_name, &remote_refs, NULL, 0)) return 0;
        }
    }
    {
        VcsRef *r = vcs_refs_find(&remote_refs, fullname);
        VcsOid remote_oid = r ? r->oid : VCS_OID_ZERO;
        vcs_refs_free(&remote_refs);
        if (!is_ancestor_or_equal(&repo->store, &remote_oid, &local_commit)) {
            ui_notify(UI_ERROR, "amivcs: rejected -- the server has commits you don't have; pull and merge first");
            return 0;
        }
    }

    if (!upload_reachable(repo, cfg, resolved_name, &local_commit)) return 0;

    /* Ref update, CAS against whatever the server currently has. */
    if (!fetch_remote_refs(cfg, resolved_name, &remote_refs, NULL, 0)) return 0;
    snprintf(fullname, sizeof(fullname), "%s%s", VCS_REF_PREFIX, head.branch);
    remote_old_hex[0] = '\0';
    {
        VcsRef *r = vcs_refs_find(&remote_refs, fullname);
        if (r) vcs_oid_to_hex(&r->oid, remote_old_hex);
    }
    vcs_refs_free(&remote_refs);

    {
        char hex[VCS_OID_HEX], query[800];
        JSON_Value *val;
        JSON_Object *obj;
        int ok;
        char name_q[400];  /* VCS_BRANCH_MAX bytes, each escaped */

        vcs_oid_to_hex(&local_commit, hex);
        if (strcmp(remote_old_hex, hex) == 0) {
            ui_notify(UI_INFO, "'%s' is up to date on '%s'.", vcs_shown(head.branch), resolved_name);
            return 1;
        }
        /* The branch name is UTF-8 and may hold '&', '+', '#' ... */
        query_escape(fullname, name_q, sizeof(name_q));
        snprintf(query, sizeof(query), "action=update-ref&repo=%s&name=%s&old=%s&new=%s",
                resolved_name, name_q, remote_old_hex, hex);

        /* No retry: a compare-and-swap, see api_request(). */
        if (!api_get_json(cfg, query, &val, &obj, 0)) return 0;
        ok = json_is_ok(obj);
        if (!ok) {
            /* The server says why: 409 "... pull and merge first", or
             * 400 for a name it does not accept. */
            report_json_error(obj, "push rejected -- pull and merge first");
        } else {
            ui_notify(UI_INFO, "Pushed '%s' to '%s'.", vcs_shown(head.branch), resolved_name);
        }
        json_value_free(val);
        return ok;
    }
}

int vcs_remote_pull(VcsRepo *repo, const AcConfig *cfg, const char *repo_name, const char *branch)
{
    const char *resolved_name = repo_name;
    VcsHead head;
    const char *branch_name;
    VcsRefList remote_refs;
    char fullname[192];
    VcsRef *r;
    VcsOid theirs_commit;
    VcsOidSet visited;
    long fetched = 0;
    int cancelled = 0;
    int ok;
    char label[256];

    if (!repo_name || !repo_name[0]) { ui_notify(UI_ERROR, "amivcs: no remote repository"); return 0; }
    if (vcs_mergestate_active(repo->amivcs_dir)) {   /* before anything is fetched */
        ui_notify(UI_ERROR, "amivcs: a merge is in progress -- resolve the conflicts and commit, "
                            "or run 'merge --abort'");
        return 0;
    }

    if (branch && branch[0]) {
        branch_name = branch;
    } else {
        if (!vcs_head_load(repo->amivcs_dir, &head)) return 0;
        if (head.detached) { ui_notify(UI_ERROR, "amivcs: HEAD is detached -- switch to a branch first"); return 0; }
        branch_name = head.branch;
    }

    if (!fetch_remote_refs(cfg, resolved_name, &remote_refs, NULL, 0)) return 0;
    snprintf(fullname, sizeof(fullname), "%s%s", VCS_REF_PREFIX, branch_name);
    r = vcs_refs_find(&remote_refs, fullname);
    if (!r) {
        ui_notify(UI_ERROR, "amivcs: no such remote branch '%s'", vcs_shown(branch_name));
        vcs_refs_free(&remote_refs);
        return 0;
    }
    theirs_commit = r->oid;
    vcs_refs_free(&remote_refs);

    vcs_oidset_init(&visited);
    ok = fetch_objects(repo, cfg, resolved_name, &theirs_commit, VCS_OBJ_COMMIT, &visited, &fetched, &cancelled);
    vcs_oidset_free(&visited);
    if (!ok) {
        if (cancelled) ui_notify(UI_WARN, "amivcs: pull cancelled");
        return 0;
    }
    if (fetched > 0) progress_line("Receiving objects", fetched, 0, 1);

    vcs_remote_fetch_tags(repo, cfg, resolved_name);   /* only warns on failure */

    snprintf(label, sizeof(label), "%s/%s", resolved_name, branch_name);
    return vcs_repo_merge_commit(repo, &theirs_commit, label);
}

/* ------------------------------------------------------------------ */
/* Tags (since 0.13)                                                   */

/* update-ref for one tag: old "" = create, new "" = delete. 1 on success.
 * A server older than 0.13 refuses refs/tags/ with 400 "Invalid ref
 * name": said so in plain words. */
static int update_tag_ref(const AcConfig *cfg, const char *repo_name, const char *fullname,
                          const char *old_hex, const char *new_hex)
{
    char query[800], name_q[400];
    JSON_Value *val;
    JSON_Object *obj;
    int ok;

    query_escape(fullname, name_q, sizeof(name_q));
    snprintf(query, sizeof(query), "action=update-ref&repo=%s&name=%s&old=%s&new=%s",
             repo_name, name_q, old_hex, new_hex);
    if (!api_get_json(cfg, query, &val, &obj, 0)) return 0;   /* CAS: no retry */
    ok = json_is_ok(obj);
    if (!ok) {
        if (AC_DTOL(json_object_get_number(obj, "code")) == 400)
            ui_notify(UI_ERROR, "amivcs: the server refuses tag '%s' -- tags need an AmiVCS server 0.13 or newer",
                      vcs_shown(fullname + strlen(VCS_TAG_PREFIX)));
        else
            report_json_error(obj, "tag update rejected");
    }
    json_value_free(val);
    return ok;
}

int vcs_remote_fetch_tags(VcsRepo *repo, const AcConfig *cfg, const char *repo_name)
{
    VcsRefList remote, local;
    VcsOidSet visited;
    long fetched = 0;
    int cancelled = 0, i, added = 0, ok = 1;

    if (!fetch_remote_refs(cfg, repo_name, &remote, NULL, 1)) return 0;
    if (remote.n == 0) { vcs_refs_free(&remote); return 1; }
    if (!vcs_refs_load(repo->amivcs_dir, &local)) { vcs_refs_free(&remote); return 0; }

    vcs_oidset_init(&visited);
    for (i = 0; i < remote.n; i++) {
        VcsRef *mine = vcs_refs_find(&local, remote.items[i].name);
        if (mine) {
            if (!vcs_oid_equal(&mine->oid, &remote.items[i].oid))
                ui_notify(UI_WARN, "amivcs: tag '%s' differs on the server -- kept yours",
                          vcs_shown(remote.items[i].name + strlen(VCS_TAG_PREFIX)));
            continue;
        }
        if (!fetch_objects(repo, cfg, repo_name, &remote.items[i].oid, VCS_OBJ_COMMIT,
                           &visited, &fetched, &cancelled)) {
            ok = 0;
            break;
        }
        vcs_refs_upsert(&local, remote.items[i].name, &remote.items[i].oid);
        added++;
    }
    vcs_oidset_free(&visited);
    if (fetched > 0) progress_line("Receiving objects", fetched, 0, 1);
    if (added > 0 && !vcs_refs_save(repo->amivcs_dir, &local)) ok = 0;
    if (added > 0 && ok) ui_notify(UI_INFO, "Fetched %d new tag(s).", added);
    if (!ok) ui_notify(UI_WARN, "amivcs: tags %s", cancelled ? "cancelled" : "not fetched completely");
    vcs_refs_free(&local);
    vcs_refs_free(&remote);
    return ok;
}

int vcs_remote_push_tags(VcsRepo *repo, const AcConfig *cfg, const char *repo_name)
{
    VcsRefList remote, local;
    int i, pushed = 0, ok = 1;

    if (!repo_name || !repo_name[0]) { ui_notify(UI_ERROR, "amivcs: no remote repository"); return 0; }
    if (!vcs_refs_load(repo->amivcs_dir, &local)) return 0;
    vcs_refs_keep_prefix(&local, VCS_TAG_PREFIX);
    if (local.n == 0) { ui_notify(UI_INFO, "No tags to push."); vcs_refs_free(&local); return 1; }
    if (!fetch_remote_refs(cfg, repo_name, &remote, NULL, 1)) { vcs_refs_free(&local); return 0; }

    for (i = 0; i < local.n && ok; i++) {
        const char *short_name = local.items[i].name + strlen(VCS_TAG_PREFIX);
        VcsRef *theirs = vcs_refs_find(&remote, local.items[i].name);
        char hex[VCS_OID_HEX];
        if (theirs) {
            if (!vcs_oid_equal(&theirs->oid, &local.items[i].oid))
                ui_notify(UI_WARN, "amivcs: tag '%s' points elsewhere on the server -- not changed "
                          "(tags never move there: push --delete-tag %s, then push --tags)",
                          vcs_shown(short_name), vcs_shown(short_name));
            continue;
        }
        ok = upload_reachable(repo, cfg, repo_name, &local.items[i].oid);
        vcs_oid_to_hex(&local.items[i].oid, hex);
        if (ok) ok = update_tag_ref(cfg, repo_name, local.items[i].name, "", hex);
        if (ok) { ui_notify(UI_INFO, "Pushed tag '%s'.", vcs_shown(short_name)); pushed++; }
    }
    if (ok && pushed == 0) ui_notify(UI_INFO, "The server has all tags already.");
    vcs_refs_free(&remote);
    vcs_refs_free(&local);
    return ok;
}

int vcs_remote_delete_tag(const AcConfig *cfg, const char *repo_name, const char *tag)
{
    VcsRefList remote;
    VcsRef *r;
    char fullname[192], hex[VCS_OID_HEX];
    int ok;

    if (!repo_name || !repo_name[0]) { ui_notify(UI_ERROR, "amivcs: no remote repository"); return 0; }
    if (!fetch_remote_refs(cfg, repo_name, &remote, NULL, 1)) return 0;
    snprintf(fullname, sizeof(fullname), "%s%s", VCS_TAG_PREFIX, tag);
    r = vcs_refs_find(&remote, fullname);
    if (!r) {
        ui_notify(UI_ERROR, "amivcs: the server has no tag '%s'", vcs_shown(tag));
        vcs_refs_free(&remote);
        return 0;
    }
    vcs_oid_to_hex(&r->oid, hex);
    vcs_refs_free(&remote);
    ok = update_tag_ref(cfg, repo_name, fullname, hex, "");
    if (ok) ui_notify(UI_INFO, "Deleted tag '%s' on the server (your copy stays).", vcs_shown(tag));
    return ok;
}

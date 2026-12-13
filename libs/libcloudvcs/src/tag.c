/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Ronny Krueger
 */
/*
 * tag.c -- see tag.h. Tags live in packed-refs next to the branches;
 * this file only adds the "refs/tags/" view on that list.
 */
#include "tag.h"
#include "repodiff.h"
#include "vcsname.h"
#include "objstore.h"
#include "ui_hooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ref_name_cmp(const void *a, const void *b)
{
    return strcmp(((const VcsRef *)a)->name, ((const VcsRef *)b)->name);
}

int vcs_repo_tags(VcsRepo *repo, VcsRefList *out)
{
    if (!vcs_refs_load(repo->amivcs_dir, out)) return 0;
    vcs_refs_keep_prefix(out, VCS_TAG_PREFIX);
    if (out->n > 1) qsort(out->items, (size_t)out->n, sizeof(VcsRef), ref_name_cmp);
    return 1;
}

/* first line of the commit message, in the local charset; "" if unreadable */
static void commit_subject(VcsRepo *repo, const VcsOid *oid, char *out, size_t outsz)
{
    VcsObjType type;
    void *data;
    long len;
    VcsCommit c;

    out[0] = '\0';
    vcs_commit_init(&c);
    if (!vcsobjstore_read(&repo->store, oid, &type, &data, &len)) return;
    if (type == VCS_OBJ_COMMIT && vcs_commit_decode(data, len, &c) && c.message) {
        char *nl;
        vcs_text_to_local_buf(c.message, out, outsz);
        nl = strchr(out, '\n');
        if (nl) *nl = '\0';
    }
    vcs_commit_free(&c);
    free(data);
}

int vcs_repo_tag_list(VcsRepo *repo)
{
    VcsRefList tags;
    int i;

    if (!vcs_repo_tags(repo, &tags)) return 0;
    for (i = 0; i < tags.n; i++) {
        char hex[VCS_OID_HEX], subject[80], name[128];
        vcs_oid_to_hex(&tags.items[i].oid, hex);
        hex[8] = '\0';
        commit_subject(repo, &tags.items[i].oid, subject, sizeof(subject));
        vcs_text_to_local_buf(tags.items[i].name + strlen(VCS_TAG_PREFIX), name, sizeof(name));
        printf("%-20s %s %s\n", name, hex, subject);
    }
    vcs_refs_free(&tags);
    return 1;
}

int vcs_repo_tag_create(VcsRepo *repo, const char *name, const char *rev, int force)
{
    VcsRefList refs;
    VcsOid oid;
    char fullname[128];
    int ok;

    if (!vcs_tag_name_ok(name)) {
        ui_notify(UI_ERROR, "amivcs: invalid tag name '%s' -- no spaces, no ~ ^ : ? * [ \\, "
                  "no '..', at most %d bytes", vcs_shown(name), VCS_BRANCH_MAX);
        return 0;
    }
    if (!vcs_repo_resolve_rev(repo, rev ? rev : "HEAD", &oid)) return 0;

    if (!vcs_refs_load(repo->amivcs_dir, &refs)) return 0;
    snprintf(fullname, sizeof(fullname), "%s%s", VCS_TAG_PREFIX, name);
    if (!force && vcs_refs_find(&refs, fullname)) {
        ui_notify(UI_ERROR, "amivcs: tag '%s' already exists (tag -f moves it)", vcs_shown(name));
        vcs_refs_free(&refs);
        return 0;
    }
    vcs_refs_upsert(&refs, fullname, &oid);
    ok = vcs_refs_save(repo->amivcs_dir, &refs);
    vcs_refs_free(&refs);
    return ok;
}

int vcs_repo_tag_delete(VcsRepo *repo, const char *name)
{
    VcsRefList refs;
    char fullname[128];
    int ok;

    if (!vcs_refs_load(repo->amivcs_dir, &refs)) return 0;
    snprintf(fullname, sizeof(fullname), "%s%s", VCS_TAG_PREFIX, name);
    if (!vcs_refs_find(&refs, fullname)) {
        ui_notify(UI_ERROR, "amivcs: no such tag '%s'", vcs_shown(name));
        vcs_refs_free(&refs);
        return 0;
    }
    vcs_refs_remove(&refs, fullname);
    ok = vcs_refs_save(repo->amivcs_dir, &refs);
    vcs_refs_free(&refs);
    return ok;
}

static void deco_add(char *deco, size_t decosz, const char *prefix, const char *name)
{
    size_t cur = strlen(deco);
    if (cur > 0 && cur + 2 < decosz) { strcat(deco, ", "); cur += 2; }
    if (prefix[0] && cur + strlen(prefix) < decosz) { strcat(deco, prefix); cur += strlen(prefix); }
    if (cur + 1 < decosz) strncat(deco, name, decosz - cur - 1);
}

void vcs_decorate(const VcsRefList *refs, const VcsOid *oid, char *deco, size_t decosz)
{
    int pass, i;
    /* branches first, then tags -- the order git log --decorate uses */
    for (pass = 0; pass < 2; pass++) {
        const char *prefix = pass == 0 ? VCS_REF_PREFIX : VCS_TAG_PREFIX;
        for (i = 0; i < refs->n; i++) {
            if (!vcs_ref_has_prefix(refs->items[i].name, prefix)) continue;
            if (!vcs_oid_equal(&refs->items[i].oid, oid)) continue;
            deco_add(deco, decosz, pass == 0 ? "" : "tag: ", refs->items[i].name + strlen(prefix));
        }
    }
}

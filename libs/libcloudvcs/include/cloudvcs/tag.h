/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Ronny Krueger
 */
#ifndef CLOUDVCS_TAG_H
#define CLOUDVCS_TAG_H

/*
 * tag.h -- lightweight tags (since 0.13): a name for a commit,
 * "refs/tags/<name>" in packed-refs next to the branches (refs.h). A tag
 * does not move by itself; "tag -f" moves it locally, the server never
 * moves one (RefStore.php: tags are immutable there, delete and push
 * again). Annotated tags (message, author) are on the wish list.
 *
 * All names here are UTF-8 without the "refs/tags/" prefix, like the
 * branch functions in repo.h.
 */

#include "repo.h"
#include "refs.h"

/* Every tag of the repository, sorted by name (strcmp). Returns 1 on
 * success (an empty list included). Free with vcs_refs_free(). */
int vcs_repo_tags(VcsRepo *repo, VcsRefList *out);

/* Prints the tags to stdout: "<name>  <8-hex> <subject>", sorted by name.
 * Returns 1 on success. */
int vcs_repo_tag_list(VcsRepo *repo);

/* Creates tag name at rev (vcs_repo_resolve_rev(): HEAD, branch, tag,
 * commit id, ~N; NULL = HEAD). An existing tag is an error unless force is
 * set. Returns 1 on success. */
int vcs_repo_tag_create(VcsRepo *repo, const char *name, const char *rev, int force);

/* Deletes the local tag name (the server keeps its copy: amivcs push
 * --delete-tag). Returns 1 on success, 0 if there is no such tag. */
int vcs_repo_tag_delete(VcsRepo *repo, const char *name);

/* The ", "-joined decoration of a log entry for oid: branch short names,
 * then "tag: <name>" for each tag, as git log --decorate. Appends to deco
 * (size decosz, NUL-terminated). */
void vcs_decorate(const VcsRefList *refs, const VcsOid *oid, char *deco, size_t decosz);

#endif /* CLOUDVCS_TAG_H */

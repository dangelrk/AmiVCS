/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Ronny Krueger
 */
#ifndef CLOUDVCS_BLAME_H
#define CLOUDVCS_BLAME_H

/*
 * blame.h -- which commit last changed each line of a file (since 0.13):
 * `amivcs blame`, the GUIs' blame window, the WebUI's blame view
 * (server/includes/Blame.php does the same in PHP).
 *
 * Like git blame, without rename detection:
 * - Every line of the file in the start commit is "open". Commits are
 *   handled children before parents, by generation number (1 + the
 *   highest generation of the parents) -- never by date, so a wrong
 *   Amiga clock cannot mix up the order.
 * - For a commit C with open lines, the file in C is diffed against the
 *   file in each parent (diff.h). An open line found unchanged in a
 *   parent moves on to the FIRST such parent, with its line number
 *   there; a line that is in no parent belongs to C.
 * - A parent without the file (added, or renamed -- no detection), or
 *   with a version that is binary or over VCS_DIFF_MAX_BYTES, takes no
 *   lines. A region whose diff needs more than VCS_DIFF_MAX_D edits is
 *   reported as replaced as a whole: its lines belong to C even if some
 *   of them are older.
 * - Stops as soon as no line is open. max_commits > 0 stops after that
 *   many commits: the lines still open belong to the commit they reached
 *   (VcsBlame.truncated = 1).
 */

#include "repo.h"
#include "diff.h"

typedef struct {
    VcsOid commit;     /* the commit that last changed the line */
    long   orig_line;  /* 1-based line number in that commit's version */
} VcsBlameLine;

typedef struct {
    char         *data;      /* the file in the start commit (malloc'd) */
    long          len;
    VcsLines      lines;     /* data split into lines (diff.h) */
    VcsBlameLine *blame;     /* lines.n entries, in file order */
    long          commits;   /* commits looked at */
    int           truncated; /* 1: stopped at max_commits */
} VcsBlame;

/* Looks up path (UTF-8 repository path, "dir/file") in commit. Returns 1
 * and the blob in *blob when found, 0 when the commit has no such file
 * (or it is a directory), -1 when an object cannot be read. */
int vcs_commit_find_file(const VcsObjStore *store, const VcsOid *commit, const char *path, VcsOid *blob);

/* Blames path in commit start. Returns 1 on success; 0 on an error,
 * already reported (no such file, binary file, cancel via ui_progress()).
 * Free *out with vcs_blame_free(), also after a failure. */
int vcs_blame(VcsRepo *repo, const VcsOid *start, const char *path, long max_commits, VcsBlame *out);
void vcs_blame_free(VcsBlame *b);

#endif /* CLOUDVCS_BLAME_H */

<?php
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ronny Krueger
if (!defined('AMIVCS_SERVER')) { http_response_code(403); exit; }

class RefStore
{
    /* Gueltiger Name ohne Praefix, dieselbe Regel wie vcs_branch_name_ok()
     * im Client (libs/libcloudvcs/.../vcsname.h), fuer Branches und Tags:
     * 1..100 Byte gueltiges UTF-8 (Umlaute erlaubt), keine Steuerzeichen,
     * kein Leerzeichen, keines von ~ ^ : ? * [ \ , kein "..", "//" oder
     * "@{", nicht mit / - . beginnend, nicht mit / . oder ".lock" endend. */
    private static function validShortName(string $n): bool
    {
        return $n !== '' && strlen($n) <= 100
            && preg_match('//u', $n) === 1
            && !preg_match('#[\x00-\x20\x7f~^:?*\[\\\\]#', $n)
            && !preg_match('#^[/.\-]|[/.]$|\.lock$#', $n)
            && strpos($n, '..') === false && strpos($n, '//') === false
            && strpos($n, '@{') === false;
    }

    /* "refs/heads/<name>" */
    public static function validBranchRef(string $ref): bool
    {
        return strncmp($ref, 'refs/heads/', 11) === 0 && self::validShortName(substr($ref, 11));
    }

    /* "refs/tags/<name>" (seit 0.13) */
    public static function validTagRef(string $ref): bool
    {
        return strncmp($ref, 'refs/tags/', 10) === 0 && self::validShortName(substr($ref, 10));
    }

    /* Nur Branches -- ausser mit $tags (action=refs&tags=1, seit 0.13), dann
     * nur Tags. Ein Client vor 0.13 fragt nie nach Tags und bekaeme sie
     * sonst als Branches. */
    public static function list(string $repoName, bool $tags = false): void
    {
        $repoId = Repos::resolve($repoName);
        $stmt = DB::get()->prepare("SELECT name, oid FROM refs WHERE repo_id = ? AND oid <> '' AND name LIKE ?");
        $stmt->execute([$repoId, $tags ? 'refs/tags/%' : 'refs/heads/%']);
        Response::ok(['refs' => $stmt->fetchAll()]);
    }

    /* Compare-and-swap ref update (plan section 7): old must match the
     * ref's CURRENT oid -- empty string means "must not exist yet" -- or
     * this refuses with 409. The pushing client is expected to pull,
     * merge locally and retry; the server never merges (ADR 09). */
    public static function updateRef(string $repoName, string $name, string $old, string $new): void
    {
        $isTag = self::validTagRef($name);
        if (!$isTag && !self::validBranchRef($name)) {
            Response::error(400, 'Invalid ref name');
        }
        /* Tags bewegen sich auf dem Server nie: anlegen (old leer) oder
         * loeschen (new leer), nicht versetzen. */
        if ($isTag && $old !== '' && $new !== '') {
            Response::error(409, "tag '" . substr($name, 10) . "' exists -- tags are immutable on the server, delete it first");
        }
        if ($new !== '' && !preg_match('/^[0-9a-f]{32}$/', $new)) {
            Response::error(400, 'Malformed new oid');
        }
        if ($old !== '' && !preg_match('/^[0-9a-f]{32}$/', $old)) {
            Response::error(400, 'Malformed old oid');
        }

        $repoId = Repos::resolve($repoName);
        $db = DB::get();

        /* Echtes Compare-and-Swap in einer Anweisung: zwei gleichzeitige
         * Pushes mit demselben "old" koennen nicht beide gewinnen. */
        if ($old !== '' && $new === '') {
            /* Loeschen: die Zeile wirklich entfernen. Bis 0.12 blieb eine
             * Zeile mit oid '' stehen, an der jede Neuanlage scheiterte
             * (migrate_003 raeumt solche Reste auf). */
            $stmt = $db->prepare('DELETE FROM refs WHERE repo_id = ? AND name = ? AND oid = ?');
            $stmt->execute([$repoId, $name, $old]);
            $ok = $stmt->rowCount() === 1;
        } elseif ($old !== '') {
            $stmt = $db->prepare('UPDATE refs SET oid = ?, updated_at = NOW() WHERE repo_id = ? AND name = ? AND oid = ?');
            $stmt->execute([$new, $repoId, $name, $old]);
            $ok = $stmt->rowCount() === 1;
        } elseif ($new === '') {
            Response::error(400, 'Nothing to do (old and new empty)');
        } else {
            try {
                $db->prepare('INSERT INTO refs (repo_id, name, oid) VALUES (?, ?, ?)')
                   ->execute([$repoId, $name, $new]);
                $ok = true;
            } catch (PDOException $e) {
                if ($e->getCode() !== '23000') {
                    throw $e;
                }
                $ok = false;   /* gibt es schon (Duplicate Key) */
            }
        }
        if (!$ok) {
            $stmt = $db->prepare('SELECT oid FROM refs WHERE repo_id = ? AND name = ?');
            $stmt->execute([$repoId, $name]);
            $current = (string)($stmt->fetchColumn() ?: '');
            /* old == new: MariaDB zaehlt beim UPDATE nur wirklich geaenderte
             * Zeilen, in derselben Sekunde wie der vorige Push also 0. Steht
             * der Ref schon dort, ist das kein Konflikt. */
            $ok = $old !== '' && $old === $new && $current === $old;
        }
        if (!$ok) {
            Response::error(409, "ref '$name' is at '$current', not '$old' -- pull and merge first");
        }
        $db->prepare('UPDATE repos SET pushed_at = NOW() WHERE id = ?')->execute([$repoId]);

        Response::ok(['name' => $name, 'oid' => $new]);
    }
}

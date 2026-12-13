<?php
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ronny Krueger
if (!defined('AMIVCS_SERVER')) { http_response_code(403); exit; }

/* Blame (seit 0.13): welcher Commit jede Zeile einer Datei zuletzt
 * geaendert hat. Dasselbe Verfahren wie im Client
 * (libs/libcloudvcs/src/blame.c, beschrieben in blame.h):
 * - Commits werden Kind vor Eltern abgearbeitet, nach Generation
 *   (1 + hoechste Generation der Eltern), nie nach Datum.
 * - Offene Zeilen eines Commits wandern zum ERSTEN Elternteil, in dem sie
 *   unveraendert stehen (Zeilendiff mit Diff::ops); was in keinem steht,
 *   gehoert diesem Commit.
 * - Keine Umbenennungserkennung; ein Elternteil ohne die Datei oder mit
 *   Binaer-/Riesenversion nimmt keine Zeilen.
 * - Nach $maxCommits Commits ist Schluss: die noch offenen Zeilen gehoeren
 *   dem Commit, bei dem sie gerade stehen ('truncated' => true).
 */
final class Blame
{
    const MAX_BYTES = 524288;   /* wie VCS_DIFF_MAX_BYTES im Client */

    /* Liefert ['lines' => [Text...], 'blame' => [[oid, origZeile]...],
     * 'commits' => n, 'truncated' => bool] oder null (keine Textdatei). */
    public static function run(RepoReader $rd, string $start, string $path, int $maxCommits): ?array
    {
        $text = self::fileText($rd, $start, $path);
        if ($text === null) {
            return null;
        }
        $lines = Diff::splitLines($text);
        $res = ['lines' => $lines, 'blame' => array_fill(0, count($lines), null),
                'commits' => 0, 'truncated' => false];
        if ($lines === []) {
            return $res;
        }

        /* alle erreichbaren Commits: oid => Eltern */
        $parents = [];
        $stack = [$start];
        while ($stack) {
            $oid = array_pop($stack);
            if (isset($parents[$oid])) continue;
            $c = $rd->commit($oid);
            $parents[$oid] = $c === null ? [] : $c['parents'];
            foreach ($parents[$oid] as $p) {
                if (!isset($parents[$p])) $stack[] = $p;
            }
        }
        /* Generationen, iterativ */
        $gen = [];
        $stack = [$start];
        while ($stack) {
            $oid = end($stack);
            if (isset($gen[$oid])) { array_pop($stack); continue; }
            $g = 0;
            $pending = false;
            foreach ($parents[$oid] as $p) {
                if (!isset($parents[$p])) continue;
                if (!isset($gen[$p])) { $stack[] = $p; $pending = true; }
                elseif ($gen[$p] > $g) $g = $gen[$p];
            }
            if (!$pending) { $gen[$oid] = $g + 1; array_pop($stack); }
        }
        arsort($gen);

        /* offen: oid => [[Ergebnisindex, Zeile (0-basiert) in dieser Version]] */
        $open = [$start => []];
        foreach ($lines as $i => $_) {
            $open[$start][] = [$i, $i];
        }
        $left = count($lines);
        $cache = [];   /* Commit -> Zeilen der Datei (oder false) */

        foreach (array_keys($gen) as $oid) {
            if ($left === 0) break;
            if (empty($open[$oid])) continue;
            $mine = $open[$oid];
            unset($open[$oid]);
            if ($res['commits'] >= $maxCommits) {
                $res['truncated'] = true;
                foreach ($mine as [$fin, $ln]) { $res['blame'][$fin] = [$oid, $ln + 1]; }
                $left -= count($mine);
                continue;
            }
            $res['commits']++;
            /* der haeufige Fall zuerst: der erste Elternteil hat dieselbe
             * Datei -- alle Zeilen wandern unveraendert weiter, ohne Text */
            $p0 = $parents[$oid][0] ?? null;
            if ($p0 !== null && isset($gen[$p0])) {
                $mineBlob = $rd->lookup($oid, $path);
                $theirBlob = $rd->lookup($p0, $path);
                if ($mineBlob !== null && $theirBlob !== null && $mineBlob['type'] === 'blob'
                    && $theirBlob['type'] === 'blob' && $mineBlob['oid'] === $theirBlob['oid']) {
                    foreach ($mine as $m) {
                        $open[$p0][] = $m;
                    }
                    unset($cache[$oid]);
                    continue;
                }
            }
            $cur = self::linesAt($rd, $oid, $path, $cache);
            $passed = array_fill(0, count($mine), false);
            if ($cur !== false) {
                foreach ($parents[$oid] as $p) {
                    if (!isset($gen[$p])) continue;
                    $pl = self::linesAt($rd, $p, $path, $cache);
                    if ($pl === false) continue;
                    $map = [];
                    foreach (Diff::ops($pl, $cur) as [$t, $a, $b]) {
                        if ($t === ' ') $map[$b - 1] = $a - 1;
                    }
                    foreach ($mine as $k => [$fin, $ln]) {
                        if ($passed[$k] || !isset($map[$ln])) continue;
                        $open[$p][] = [$fin, $map[$ln]];
                        $passed[$k] = true;
                    }
                }
            }
            /* dieser Commit ist erledigt: seine Version braucht keiner mehr */
            unset($cache[$oid]);
            foreach ($mine as $k => [$fin, $ln]) {
                if (!$passed[$k]) {
                    $res['blame'][$fin] = [$oid, $ln + 1];
                    $left--;
                }
            }
        }
        return $res;
    }

    private static function fileText(RepoReader $rd, string $commit, string $path): ?string
    {
        $node = $rd->lookup($commit, $path);
        if ($node === null || $node['type'] !== 'blob' || $rd->blobSize($node['oid']) > self::MAX_BYTES) {
            return null;
        }
        $data = $rd->bytes($node['oid'], RepoReader::TYPE_BLOB);
        if ($data === null || RepoReader::isBinary(substr($data, 0, 8192))) {
            return null;
        }
        return $data;
    }

    /* Zeilen der Datei in $commit, false wenn nicht vorhanden/kein Text */
    private static function linesAt(RepoReader $rd, string $commit, string $path, array &$cache)
    {
        if (!array_key_exists($commit, $cache)) {
            $t = self::fileText($rd, $commit, $path);
            $cache[$commit] = $t === null ? false : Diff::splitLines($t);
        }
        return $cache[$commit];
    }
}

-- SPDX-License-Identifier: GPL-3.0-or-later
-- Copyright (C) 2026 Ronny Krueger
-- Migration 004: eigenes Verwaltungskonto "admin".
-- Ab jetzt ist ein Konto mit is_admin = 1 ein reines Verwaltungskonto:
-- keine Repositories, kein Zugang fuer Clients (api.php antwortet 403),
-- keine App-Passwoerter; die Weboberflaeche zeigt ihm nur die
-- Benutzerverwaltung und die eigenen Einstellungen. Normale Benutzer sind
-- nie Administratoren.
--   * users.must_change_pw: Weboberflaeche erzwingt beim naechsten Login
--     einen Passwortwechsel (fuer admin und fuer neu angelegte Benutzer).
--   * Bisherige Administratoren werden zu normalen Benutzern -- sonst
--     kaemen sie in der Weboberflaeche nicht mehr an ihre Repositories.
--   * Legt "admin" mit dem Passwort 12345 an; es muss beim ersten Login
--     geaendert werden. Gibt es schon einen Benutzer "admin", bleibt er
--     unveraendert (INSERT IGNORE) -- dann ein Verwaltungskonto mit
--     bin/amivcs-admin.php user:add --admin <name> anlegen.
-- Einspielen mit: mysql -u root -p amivcs < migrate_004.sql
-- Bricht ab, wenn die Spalte schon existiert -- vorher pruefen mit
--   SHOW COLUMNS FROM users LIKE 'must_change_pw';

ALTER TABLE users
    ADD COLUMN must_change_pw TINYINT(1) NOT NULL DEFAULT 0;

UPDATE users SET is_admin = 0;

INSERT IGNORE INTO users (username, pass_hash, display_name, is_admin, must_change_pw)
    VALUES ('admin', '$2y$10$eLu2XqxUcynB1V/uhO4GUeynzMde/VrC.tAEMIu.MQiYlRqqWHJ7q', 'Administrator', 1, 1);

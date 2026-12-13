-- SPDX-License-Identifier: GPL-3.0-or-later
-- Copyright (C) 2026 Ronny Krueger
-- Migration 003 (Server 0.13): geloeschte Refs wirklich entfernen. Bis
-- 0.12 blieb beim Loeschen eines Branches eine Zeile mit leerer oid
-- stehen; an ihr scheiterte jede Neuanlage unter demselben Namen. Seit
-- 0.13 loescht der Server die Zeile selbst, hier gehen die alten Reste.
-- Ist eingespielt, wenn: SELECT COUNT(*) FROM refs WHERE oid = ''; 0 liefert.
-- Ein zweites Einspielen schadet nicht.
-- Einspielen mit: mysql -u root -p amivcs < migrate_003.sql

DELETE FROM refs WHERE oid = '';

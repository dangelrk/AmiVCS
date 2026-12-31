# AmiVCS-Server auf @VERSION@ aktualisieren

Diese Anleitung ist für einen **schon laufenden** AmiVCS-Server. Für eine
Neuinstallation gilt `INSTALL.md`; dort legt `schema.sql` die Datenbank
gleich vollständig an, Migrationen braucht es dann nicht.

Die Befehle gehen von den Pfaden aus `INSTALL.md` aus (`/var/www/amivcs`,
Datenbank `amivcs`, Webserver-Gruppe `apache`) und werden in diesem Ordner
ausgeführt, also dort, wo `server/` liegt.

## Welche Migrationen brauche ich?

Eine Migration ändert die Datenbank. Jede wird **genau einmal** eingespielt,
in der Reihenfolge ihrer Nummer, **vor** dem Kopieren der neuen Dateien.

| Server bisher | einspielen |
|---|---|
| 0.14 und 0.15 | keine, nur die Dateien kopieren (Schritte 1, 3 und 4) |
| 0.13 | `migrate_004.sql` |
| 0.1 bis 0.12 | `migrate_003.sql`, `migrate_004.sql` |
| älter als 0.1 | `migrate_001.sql` bis `migrate_004.sql` |

Ob eine Migration schon eingespielt ist, zeigt die Abfrage oben in der
jeweiligen Datei:

| Migration | ist eingespielt, wenn |
|---|---|
| `migrate_001.sql` | `SHOW COLUMNS FROM users LIKE 'is_admin';` eine Zeile liefert |
| `migrate_002.sql` | `SHOW CREATE TABLE refs;` `name` als `varbinary(191)` zeigt |
| `migrate_003.sql` | `SELECT COUNT(*) FROM refs WHERE oid = '';` `0` liefert |
| `migrate_004.sql` | `SHOW COLUMNS FROM users LIKE 'must_change_pw';` eine Zeile liefert |

`migrate_001.sql`, `migrate_002.sql` und `migrate_004.sql` lassen sich
nicht zweimal einspielen; `migrate_003.sql` räumt nur auf und schadet auch doppelt nicht.

## Schritt für Schritt

1. **Sichern** – Dateien und Datenbank:
   ```sh
   sudo tar czf /root/amivcs-backup-$(date +%Y%m%d).tgz -C /var/www amivcs
   sudo mysqldump amivcs > /root/amivcs-db-$(date +%Y%m%d).sql
   ```
2. **Datenbank nachrüsten** – nur, wenn die Tabelle oben eine Migration
   nennt, als MariaDB-root:
   ```sh
   sudo mysql amivcs < server/sql/migrate_001.sql
   sudo mysql amivcs < server/sql/migrate_002.sql
   sudo mysql amivcs < server/sql/migrate_003.sql
   sudo mysql amivcs < server/sql/migrate_004.sql
   ```
3. **Dateien kopieren.** Das Archiv enthält keine `config.php`, die
   vorhandene bleibt erhalten. `server/.` mit Punkt, damit die
   `.htaccess`-Dateien mitkommen:
   ```sh
   sudo cp -r server/. /var/www/amivcs/
   sudo chown -R root:apache /var/www/amivcs
   sudo chmod -R u=rwX,g=rX,o= /var/www/amivcs
   sudo chmod 640 /var/www/amivcs/config.php
   ```
4. **Prüfen:**
   ```sh
   curl -u bob:geheim "https://amivcs.example.com/api.php?action=status"
   ```

## Was sich geändert hat

**Seit 0.14** nur Versionsnummer und Lizenzangabe (GPL Version 3), keine
Änderung an Datenbank oder Funktion. Der Rest betrifft ältere Server.

- **Eigenes Verwaltungskonto `admin` (`migrate_004.sql`).** Ein Administrator ist ein **reines Verwaltungskonto**: Er legt
  Benutzer an und verwaltet sie, hat aber selbst keine Repositories, sieht in der
  Weboberfläche nur *Benutzer* und *Einstellungen* und kann sich mit keinem
  Programm (`api.php`) verbinden. Normale Benutzer sind nie Administratoren.
  Die Migration legt `admin` mit dem Passwort **`12345`** an; gleich nach
  dem Update unter `/web.php` anmelden, die Weboberfläche verlangt sofort
  ein eigenes Passwort. **Alle bisherigen Administratoren werden zu
  normalen Benutzern** und behalten ihre Repositories. Gibt es schon einen
  Benutzer `admin`, bleibt er ein normaler Benutzer; dann mit
  `bin/amivcs-admin.php user:add --admin <name>` ein Verwaltungskonto
  anlegen. Neue Benutzer lassen sich mit dem Zwang anlegen, das
  Startpasswort beim ersten Web-Login zu ersetzen; die Programme sind
  davon nicht betroffen.

- **Tags:** Der Server nimmt jetzt auch `refs/tags/<name>` an
  (`amivcs push --tags`). Tags lassen sich anlegen und löschen, aber nicht
  verschieben. Die Weboberfläche hat einen Reiter „Tags“, und in der
  Auswahl von Branch/Commit stehen die Tags mit. Ältere Programme (bis
  0.12) bekommen Tags nie zu sehen: Der Server liefert sie nur, wenn
  ausdrücklich danach gefragt wird.
- **Blame:** Eine Textdatei in der Weboberfläche hat den Knopf „Blame“
  (wer welche Zeile zuletzt geändert hat). Gelesen werden höchstens 500
  Commits; `AMIVCS_BLAME_MAX_COMMITS` in `config.php` ändert das.
- **Gelöschte Refs** entfernt der Server jetzt wirklich. Bisher blieb eine
  leere Zeile stehen, an der ein neuer Branch mit demselben Namen
  scheiterte. `migrate_003.sql` räumt die alten Reste auf.
- Behoben: Das Ändern des Standard-Branches in den Repository-Einstellungen
  brach mit einem PHP-Fehler ab.

`status` und die Fußzeile der Weboberfläche nennen jetzt die Version des
Servers (@VERSION@); bisher stand dort immer `0.1`, auch bei neueren Servern. Ein
Programm ab 0.13 erkennt einen alten Server daran, dass er Tags mit „Invalid ref name“
ablehnt, und sagt das so.

## Zurück zur alten Fassung

```sh
sudo tar xzf /root/amivcs-backup-JJJJMMTT.tgz -C /var/www
sudo mysql amivcs < /root/amivcs-db-JJJJMMTT.sql
```

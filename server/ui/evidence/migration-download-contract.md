# Legacy migration and download boundaries

Source: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Static inspection only; none of these entry points was executed.

## Profile loading and migration

`ui/profile_loader.php` enumerates legacy profile PHP files, sorts by modification
time, selects an allowed session path or the default, and requires that PHP.
It reapplies bootstrap options and includes automatic backup support. This is
executable configuration loading, not native profile JSON transfer.

`ui/core/migrate_profiles.php` runs migration while rendering the page, without
an explicit POST gate in this handler. It requires each missing NPC's legacy
profile PHP, creates by name, looks up by the filename hash, maps legacy fields,
and merges available game-log base data. Existing hash matches are archived
without repeating migration. Both branches suppress rename errors, so the
printed archive-success message does not establish a successful move. The
handler does not check the update result before archiving. It finishes with an
all-NPC backup call; transitive bootstrap/backup behavior remains unverified.

The small override list restores only keys that existed before the include;
it is not isolation of all globals changed by executable configuration.
Native migration requires a separate reviewed data-only mapping, stable actor
identity, duplicate policy, transaction/recovery boundaries and verified archival.
Existing native profile transfer and NPC backup cannot establish donor migration.

## Database export

`ui/export_db.php` writes a shared temporary password file, invokes a shell
database dump against a fixed legacy database, writes a date-named file into a
web data directory, and redirects to that path without checking command success.
No credentials are reproduced here. This is not a scoped native download API.
Database backup ownership, authorization, secret handling, consistent snapshot,
artifact isolation, retention and recovery remain required before exposing it.

## Extension archive

`ui/herika_heal_download.php` recursively adds the legacy healing extension's
files and empty directories to a temporary ZIP, streams it, then unlinks it.
The traversal does not explicitly reject symbolic links or bound size/depth,
and individual additions and archive close are not checked. Its fixed root is
not evidence of an approved native downloadable package or dependency closure.
No archive, extension files, database, profile PHP or backup was read/executed
through these handlers. Browser, recovery and independent review remain open.

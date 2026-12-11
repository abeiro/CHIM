# Player page evidence

This slice supplies `/ui/configuration?tab=player` with Player Information,
Player Bio and Player Voice panels. It selects the active playthrough by
 default, or the explicit `playthrough` query parameter. A selector shows up to
50 recent playthroughs and retains the explicitly opened record. The existing
entity editor remains available for the full paged playthrough list.

Bio uses the existing revision-checked background editor unchanged, including
conflict handling, unknown-outcome recovery and unsaved-edit protection. Voice
uses the existing per-key global-setting editor, limited to the player group.
The page never writes on load. The obsolete statement that dialogue does not
consume background was removed: ContextManager reads the saved background.

Validation on an isolated migrated database, with disposable fixtures:
- VM renderer checks: no active playthrough, active default, explicit inactive
  playthrough, correct background read and zero writes on load.
- Existing NPC renderer probe: list/detail values, reload, Back/Cancel,
  empty/error states; zero writes.
- JavaScript syntax, PHP syntax and diff whitespace checks.
- HTTP page/style reachability at root and nested installation prefixes.

The VM uses small element doubles; it is not a DOM or browser test. Browser
screenshots, keyboard behavior and layout at 1440/768/390 remain unverified.
No provider calls, gameplay testing or deployment occurred.

Still absent: legacy player-name/appearance editing, statistics, inventory and
diary operations. They need supported ownership and edit contracts; this page
does not present fabricated controls for them. This is a partial Player port,
not full donor parity or completion of the overall UI port.

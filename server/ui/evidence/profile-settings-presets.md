# Profile Settings Presets

> Historical development evidence. For current database setup and recovery, see [server releases](../../SERVER-RELEASES.md).

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`, read with
`git show` only. Sources: `ui/core/core_profiles.php` lines 2047–2600 (row,
dialogs and script), `ui/api/chim_profile_manager.php` lines 231–273
(`apply_preset`, `save_preset_new`, `overwrite_preset`, `export_preset`,
`import_preset`), `lib/core/settings_presets.php` lines 1–220 and 399–755, and
`lib/core/database_schema/profile_settings_presets.sql`. First written on draft
#296 `f1c6c407`; replayed onto `unstable` `3b68f8c` with Profiles as the fifth
Settings tab (below), and last verified on `unstable`
`4cb2f36f55a08665245453c5a5dc0dedb9a382d0`. Global presets (`ui/api/chim_settings_presets.php`) are
out of scope.

## Donor behavior

- Row under the editor toolbar: label **Profile Preset**, select **Choose
  preset…**, **Apply**, **Save as new…**, **Overwrite…**, **Export**,
  **Import**, and a polite status line. Choosing a preset only shows its
  description. Overwrite and Export are enabled only for custom presets.
- Apply confirms with *Apply "P" to "N"?* / *This saves immediately. Any unsaved
  edits to "N" will be discarded.* / **Apply Preset**, then reloads the profile
  and shows a session notice. Overwrite confirms with *Overwrite "P"?* / *The
  preset will be replaced with the current settings for "N".* / **Overwrite
  Preset**. Save as new asks **Preset name** (prefilled with the profile name,
  max 60) with **Cancel** / **Save Preset**; Enter submits, Escape cancels.
- Export downloads `slug_profile_preset.json` (format
  `chim-profile-settings-preset`, version 1). Import refuses files over 256 KB
  in the browser and the handler, and stores a unique "(Imported)" name.
- Storage: names 1–60 characters, unique without regard to case; four built-in
  names are reserved. No delete operation is reachable.
- Four built-ins (Default, Local LLM, Follower, Passive) and every custom preset
  manage the same 18 legacy keys: `CONTEXT_HISTORY`, `CONTEXT_HISTORY_DIARY`,
  `CONTEXT_HISTORY_DYNAMIC_PROFILE`, `MAX_WORDS_LIMIT`, `DYNAMIC_PROFILE_ENABLED`,
  `MIDDLE_TERM_MEMORY_ENABLED`, `AUTO_DIARY_ENABLED`, `AUTO_DIARY_WAIT_ENABLED`,
  `MATERIALIZE_DIARY_ENABLED`, `LATEST_DIARY_CONTEXT_ENABLED`,
  `LLM_RANDOMIZER_ENABLED`, `RECHAT_H`, `RECHAT_P`, `RECHAT_ALLOW_ACTIONS`,
  `BORED_EVENT`, `RPG_COMMENTS_CHANCE`, `COMBAT_BARK_COOLDOWN`, `QUEST_COMMENT`.
  Apply unsets all 18 from profile metadata, then writes the four values and the
  preset's overrides, in one transaction, keeping other metadata and columns.
- Save/overwrite capture the unsaved editor form; a missing value key captures
  the donor default. Neither checks a profile or preset revision.

## Why built-ins and donor keys are not ported

`donor-settings-native-crosswalk.csv` marks all 18 keys `legacy-key-not-accepted`.
Only four have even a related native setting, and the existing contracts reject
them as aliases: `CONTEXT_HISTORY` 0–200 versus `context.max_events` 1–200;
`MAX_WORDS_LIMIT` versus `dialogue.reply_word_target` 0–200, which is a target,
not a limit; `RPG_COMMENTS_CHANCE` versus post-combat
`dialogue.companion_comments.chance`; `MIDDLE_TERM_MEMORY_ENABLED` versus
`memory.middle_term.enabled`, with no proven generation parity (see
`settings-remaining-contracts.md`, `settings-dialogue-semantics.md` and
`settings-memory-semantics.md`). The other 14 have no native control. The four
built-ins are value bundles over those keys, so offering them would mean
choosing new native values. That is a product decision this slice does not make.
Donor files are refused, naming their keys, rather than partially imported.

## Native contract

- Store `core_profile_settings_preset` (migration `Version20261122200000`,
  after `unstable`'s newest `Version20261122190000`; the first draft's
  `Version20261122120000` would have sorted before that merged migration, so it
  was renamed): name (60), case-folded
  `name_key` (unique, 180, because lowercasing can lengthen a name: 60 × U+0130
  folds to 120 code points), `revision`, JSONB `snapshot`, timestamps. Like its
  peers the migration uses plain `CREATE TABLE`, so a stray table of another
  shape fails it instead of passing silently. Rollback is refused.
- The 500-preset limit is counted under a transaction-scoped advisory lock taken
  last in every insert, so concurrent inserts of different names count one
  after another and the list can never pass 500.
- A snapshot lists every profile-scoped ConfigManager key at capture time,
  either in `settings` (explicit value, false/zero/blank kept) or in `inherit`.
  Values are canonical, as `explainProfile` resolves them, and re-validated on
  every apply and export. A later non-profile or unknown key is refused by name.
- Capture reads the **saved** profile under a row lock and needs the override
  revision of every profile-scoped key, as the editor read them. Unsaved setting
  drafts block Save as new and Overwrite in the UI, rather than being captured
  or saved implicitly. Invalid saved overrides and malformed metadata are 409s.
- Apply locks the preset (expected revision) and the profile (expected override
  revisions), then removes the snapshot's keys and their legacy spellings and
  writes its values. Only those entries of the `settings` object are rewritten,
  in the database (`jsonb` operators on PostgreSQL, `json_remove`/`json_set` on
  SQLite), so the rest of the metadata keeps its stored JSON exactly: unknown
  settings, empty and numeric-key objects, and large or precise numbers. An
  earlier draft decoded and re-encoded the whole column in PHP, which turned
  `{}` into `[]`, `{"0":"keep"}` into a list and a 30-digit integer into a
  float. The stored entries of the snapshot's keys are compared with its values,
  with object keys sorted at every depth, list order kept and scalar types exact,
  because JSONB reorders keys. An unchanged result reports `changed: false` and
  runs no UPDATE. On SQLite a stored spelling containing `"` or a control
  character is refused (409) rather than written through a JSON path. An
  invalid saved override refuses Apply with "Repair it before
  applying a preset". Keys added after capture are kept and reported. Unknown
  legacy keys, other metadata, label, prompt, slot, connectors, NPCs and rules
  are untouched. Overwrite increments the revision, so an earlier selection is
  refused. Import stores only; it never applies.
- Existing local access, the 1 MiB body limit (256 KB + 1 KiB envelope for
  import; its oversize message now says "at most 257 KiB", not "0 MiB"),
  `no-store` and the edit API's logged-class-only 500 handling apply. The
  backend adds separate lines to `Database.php` and `api/v1/editing/index.php`.
  The UI adds no asset route, so `ui/public/index.php` is unchanged.

## Settings tab row

Profiles is the fifth tab in the Settings row, after Prompt & Rechat, Memory &
Others, Context & Knowledge and Connectors. That row replaces the separate
Global defaults / Profiles scope links. It is server-rendered in
`settings.twig` as links (`nav`, "Settings sections"), and `aria-current`
marks the open tab. On the global page a plain click on a category switches it
in place, as the old category tabs did, and records `settings_tab` for reload
and Back. Modifier clicks open a new browser tab. Every other link in the row,
and every category link from Profiles, is a guarded page change: with drafts
it offers Cancel, Discard and Save All. A category link keeps its own
`settings_tab`; other guarded links carry the current one, as before. Inside
Profiles, the profile's own categories stay an ARIA tab list with arrow keys
("Profile setting categories"). Its tabs are smaller and have no outer frame,
so the row reads as part of the editor. The open profile category is kept in
`profile_tab`, and guarded links to a profile carry it. So `settings_tab` keeps
the last global category through profile category changes, profile switches
and Apply, and the Settings navigation link returns to it. A profile opens
`profile_tab`, else `settings_tab` when the profile has that category, else
Prompt & Rechat. Confirmed Save All on a guarded departure, like Discard, makes
Back reload the page instead of restoring it from the back/forward cache.
Routes, legacy `tab=globals`, `tab=profiles`, `scope=profile`, `profile=` and
`settings_tab` links are unchanged.

## UI

The `ChimProfilePresets` component at the top of `ui/assets/settings.js` (the
already registered Settings asset; same `bind(root, options)` contract) renders
the donor row into a placeholder below
the Profiles editor toolbar, with the donor labels, confirmation texts, busy
labels, status messages and session notice. Every control, Import included,
waits for the first list load, so an import cannot be overwritten by an older
list answer. Dialogs are native `<dialog>`
elements (focus containment, Escape) as elsewhere in Settings; Escape and
Cancel are refused while a request runs, and focus returns to the trigger. The
added sentences say what a preset contains. Unknown write outcomes block later
preset writes until reload. At 768 px and narrower the select and Apply take
the full width and the other four actions form two columns.

Apply reloads the profile at the page's own URL, keeping `profile`,
`settings_tab`, `profile_tab` and the list page. From a canonical URL the
reload target equals the page's URL, so the browser replaces the drafted
history entry rather than adding one. From a legacy bookmark
(`tab=profiles&profile=3`) the canonical target differs, so Apply adds one
entry. Either way the discarded draft is not restored: the dialog has
already discarded it, and Back shows the saved state. A changed Apply also
stamps the profile in this tab's session storage. An older clean page of
the same profile, restored by Back from the back/forward cache, sees the stamp
is newer than its own read and reloads from saved state. Pages with drafts and
pages of other profiles or the global settings are left as they are.
Apply protects every unsaved editor draft, not only
setting drafts: the confirmation counts the drafts and names their areas (name,
slot or prompt; connector selections; profile settings) and the confirm button
becomes **Discard Edits and Apply**. The drafts are fingerprinted when the
dialog opens. If they differ when Apply is confirmed, nothing is sent and the
dialog asks again with the new description. If they differ when the answer
arrives, the preset is reported as applied but the page is not reloaded, the
drafts stay, and presets are locked because the editor's revisions are stale.
While Apply runs it is a guarded editor write, like the native saves and the
setting copy: `busy` is set, so Save, Save All, profile switches, list paging,
New, Delete, Copy and departures wait. An unknown or incomplete answer sets
the editor's `uncertainPreset`, which keeps the page dirty, makes in-page
navigation require a reload and asks before leaving. Save as new and Overwrite
still read saved settings and are blocked only by unsaved setting drafts.

## Verification and limits

### Final on `unstable` `4cb2f36` (2026-11-22)

Re-run on base `4cb2f36f55a08665245453c5a5dc0dedb9a382d0` with the same
disposable WSL stage, PHP 8.4.27, PostgreSQL 17 and fictional fixtures as
below:

- Edge 158 (`Edg/158.0.4370.33`): 58/58 at the root, under the nested
  `/fixture/chim` prefix, and from the legacy `tab=profiles&profile=3`
  bookmark, with the checks listed below. The Back check also requires the
  just-applied word target (25 → 0). Before the stale-page fix, the nested run
  failed only that check (57/58). The restored page still had a script marker
  set before Apply, so it was the cached earlier page of the same profile. It
  had one word-target field, showing 25 while 0 was saved. With the fix, the
  canonical runs kept history at 12 entries, and Back reloaded that page with
  0 and the saved label. The legacy run went from 12 to 13 entries, and Back
  returned to the bookmark URL with 0 and no discarded draft.
- The connected effect checks passed in all three runs: only Fixture Target
  and its assigned NPC changed, explicit 0, "" and false were written as
  profile overrides, and globals, NPC overrides and the other profiles were
  unchanged. Through the edit API on PostgreSQL, Apply kept unrelated metadata
  and settings as exact JSON (`{}`, `{"0":"keep"}`, 30-digit integer,
  `0.1000000000000000000000000000001`, `1.50`), removed `CONTEXT_MAX_EVENTS`
  and the inherited `oghma.enabled`, and kept label, slot and prompt. A
  repeated Apply answered `changed: false` with no new row version (`xmin`
  12519). Stale override and preset revisions answered 409.
- Upgrade: the baseline has 68 migrations and this checkout 69 (+
  `Version20261122200000`). A fresh install applied 69 (0.24 s). The baseline
  installed 68, ending `Version20261122190000`, with no preset table. The
  upgrade then ran one migration (0.06 s). The profile and NPC row hashes were
  the same before and after (`e59d822f…`, `872f7ed1…`). The fresh and upgraded
  schemas were identical (1865 lines), and both recorded the same versions.
- Focused Edit and ConfigManager suites (PHPUnit 13.4.5): 170 tests, 2964 assertions, OK with one
  skip and one PHPUnit deprecation notice.

### Historical: on `unstable` `3b68f8c` (2026-11-22)

Run in a disposable WSL stage (PHP 8.4.27) of this checkout. The stage used the
Composer tree of a stage with an identical `composer.lock` (same sha256), and a
socket-only PostgreSQL 17 cluster. Fixtures were fictional: profiles "Fixture
Default", "Fixture Source", "Fixture Target" and "Fixture Bystander"; NPCs
"fixture alda" (Target), "fixture brannoc" (Bystander, with an NPC override of
0) and "fixture cyra" (unassigned); and one global override. No live database,
deployed controller, provider or user data was used.

- `php -l` passes on the changed PHP files, `settings.twig` parses in Twig, and
  `node --check` passes on `settings.js` and `settings-page.js`.
- `tests/Edit/ProfileSettingsPresetTest.php`: 8 tests, 67 assertions, OK.
  `tests/Edit`: 121 tests OK. `tests/ConfigManager`: 49 tests OK, 1 skipped.
  The stage had a `config/config.inc.php` that pointed at the disposable
  cluster. The only notice is PHPUnit's deprecation of the
  `--do-not-cache-result` flag used. The metadata regression
  (`testApplyKeepsUnrelatedJsonExactly`, SQLite) fails against the earlier
  draft's DAO and entity, which stored
  `{"third_party":[],"indexed":["keep"],"big":1.2345678901234568e+29,"fraction":1.5,…}`.
- `doctrine-migrations migrate` on an empty database ran all 68 migrations,
  ending `Version20261122190000`, `Version20261122200000`; `\d` showed the
  table, its three checks and the unique `name_key`.
- Install and upgrade in a separate socket-only cluster, with a stage of
  `3b68f8c` (from `git archive`) and a stage of this checkout. Fresh install:
  68 migrations in 0.23 s. Upgrade: the baseline installed 67, ending
  `Version20261122190000` (0.20 s), with no preset table. Fictional profiles
  and an NPC with unrelated JSON were added. This checkout then ran exactly one
  migration (0.06 s). The md5 of the profile and NPC rows was the same before
  and after, and the fresh and upgraded schema-only dumps were identical apart
  from pg_dump's random `\restrict` tokens, which were filtered out. Both
  databases recorded the same 68 versions.
- Through the edit API on the disposable cluster, Apply to a fictional profile
  whose metadata held `{}`, `{"0":"keep"}`, `[3,1,{}]`, a 30-digit integer,
  `0.1000000000000000000000000000001`, `1.50`, unknown settings (`{}`, `[]`,
  `{"1":2}`, `UNKNOWN_LEGACY`), the legacy `CONTEXT_MAX_EVENTS` and the
  profile-scoped `oghma.enabled` (inherited in the preset) answered
  `changed: true`. In `metadata::text`, everything outside `settings` and the
  unrelated settings were byte-identical. `CONTEXT_MAX_EVENTS` and
  `oghma.enabled` were removed, the preset's values were written, and label,
  slot and prompt were kept. A repeated Apply answered `changed: false` with
  `xmin` unchanged. Apply with the pre-apply override revisions, and with a
  stale preset revision, answered 409 and left the row unchanged.
- With the preset asset folded into `settings.js`, `/ui/assets/profile-presets.js`
  answers 404 and the Settings page no longer references it.

Microsoft Edge 158 (headless, over the DevTools protocol, trusted mouse and key
input), 58 checks on that source, all passed:

- At 1440 × 900 the five tabs share one line, and at 390 × 844 they form a
  two-column block. Neither width has horizontal overflow of the page or
  `#main-content`. The old scope navigation is gone, and the global editor has
  no tab list of its own. Prompt & Rechat opens by default; a plain click and
  Tab + Enter switch categories in place with `aria-current` (focus outline:
  solid 2 px). Profile categories render at 13 px and 32 px high, against the
  row's 14 px and 40 px. Arrow keys still move between them.
- From a global draft, Profiles opens the leave dialog with focus on Cancel.
  Escape and Cancel keep the draft, with focus back on Profiles. Discard leaves
  without a write. Back restores the prior global category (Context &
  Knowledge) without the discarded draft. Save All saves the draft, then opens
  Profiles. Back from there reloads the global page with the saved value, and
  Profiles then opens without a leave dialog. From a profile name draft, a
  category link asks first; Cancel keeps the draft and focus on the link, and
  Save All saves the name (overrides untouched) and opens that global category.
- From Context & Knowledge, Profiles, then the profile category Connectors and
  a switch to another profile, the URL keeps `settings_tab=context-knowledge`
  with `profile_tab=global-connectors`. The Settings navigation link opens
  Context & Knowledge, and Back steps through both profiles to it.
- Legacy `tab=profiles&profile=3`, `tab=globals&settings_tab=ai-memory` and
  `scope=profile&profile=4&settings_tab=context-knowledge` open the expected
  profile or category. A sidebar profile link keeps the profile category.
  Reload keeps the selected profile, and Back returns to the one selected
  before.
- In the browser, Save as new (Enter submits) and Export ran. The downloaded
  file holds explicit 0, "" and false. Import of that file stored "Fixture
  Quiet (Imported)", and Overwrite took revision 1 to 2. Overwrite after a
  concurrent change to the source profile, and Apply of a preset overwritten
  elsewhere, were both refused ("Nothing was changed"), with rows unchanged.
- Apply with an unsaved name draft named "1 unsaved edit (name, slot or
  prompt)" with **Discard Edits and Apply**. Escape kept the draft and returned
  focus to Apply. Confirming reloaded the profile with the saved name and the
  notice, keeping `profile=3`, `settings_tab=ai-memory`,
  `profile_tab=global-connectors` (chosen just before Apply) and
  `profile_offset`. History length stayed 12, and Back opened the earlier
  entry with the saved name. Before/after snapshots of `/config`, every profile and NPC
  `/settings` and the stored rows changed only Fixture Target and its assigned
  NPC. Target got 0, "" and false as profile overrides, and kept
  `UNKNOWN_LEGACY`, `note`, prompt, slot and label. Fixture Bystander's NPC
  override, the unassigned NPC, the other profiles and the global values were
  unchanged. At 390, with "Fixture Quiet" selected and the row scrolled into
  `#main-content`, the select, Apply and the four actions (two columns) are all
  in view, enabled, at least 36 px high and reachable by hit testing. The
  label is tied to the select. The Apply dialog fits the viewport and Escape
  writes nothing.
- This run found that Save as new left focus on the page body: the closing
  code focused the trigger while the row was still disabled. The row is now
  re-enabled first, and the check passes. No page exceptions, console errors
  or native dialogs.

### First draft on `f1c6c407` (not re-run on this base)

The following ran only on the first draft, on PostgreSQL 17.12 with fixture
profiles: HTTP checks of every operation with `Cache-Control: no-store`
(including the other-case name, stale revisions and the donor-file 400, and a
60 × U+0130 name with a 120-character key); repeated Apply answering `changed:
false` with `xmin` unchanged (811 → 811; the old plain `!==` comparison rewrote
the row, 811 → 826); the 500-row capacity race (a concurrent insert waited
about 1.5 s, then got 409, leaving 500 rows); Import disabled while the first
list request was held; the 390 select-height fix; and a stubbed Node harness
of 11 cases.

Not run: screen-reader output, a second browser engine, the game, the capacity
and held-request checks above on `3b68f8c` or `4cb2f36`, and Apply on the
upgraded database (the upgrade check covered migrations and retained rows).
The nested URL prefix is covered only by the Edge run above. A stored number
outside PHP's float range, such as `1e400`, makes the existing
`GET /profile/{id}/settings` answer 400 ("Inf and NaN cannot be JSON encoded"),
so that profile cannot be opened in the editor. That read path is unchanged
here.

Follow-up (design): a preset stores every profile key at capture time. If a key
is later removed, moved out of profile scope or given a tighter range, presets
holding it can no longer be applied or exported, and with no delete operation
and the 500 limit they stay in the list. Decide this with the 18 donor keys and
the built-in presets.

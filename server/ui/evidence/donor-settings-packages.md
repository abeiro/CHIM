# Donor settings package compatibility

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Standalone `ui/js/settings-portability.js` was excluded by the original
PHP/HTML candidate scanner. It is loaded by Global Settings, Player and
Narrator management, with backend `ui/cmd/settings_portability.php`.

## Source contract

| Donor scope / package_type | Payload besides common envelope | Current native boundary |
| --- | --- | --- |
| player / chim_player_settings | 19 settings and optional tts_connector label/driver reference | Player Bio and native voice settings do not implement this legacy package or all its name/appearance/diary/provider fields. A connector match by label/driver is not an authorized native identity mapping. |
| narration / chim_narration_settings | 33 settings, nine prompt keys and optional profile label reference | Native narrator ownership/checkpoints, settings and prompt contracts differ. Do not bind the package to an NPC by name or numeric convention, or replay private narrator state. |
| global / chim_global_settings | 57 declared settings | Native Global Settings transfer uses its own schema. Similar names do not establish compatible Rechat, memory, quest, Background Life, action, event-filter or translation behavior. |

[`donor-settings-fields.csv`](donor-settings-fields.csv) records all 109
declared settings, nine narration prompt keys and two external references.
It is a source manifest, not an approved native field mapping. Types are donor
normalizer identifiers; they are not native JSON schemas or range validation.

The common envelope includes package_type, export_version, exported_at and
settings. The donor intentionally omits live playthrough data, numeric connector
IDs, credentials and local service URLs. Player export references a TTS
connector by label/driver; narration references a profile by label. Native
conversion must use explicit reviewed local selections instead of selecting a
first name/label match.

The client selects a JSON file up to 1 MiB, checks its scope/package, confirms
the field count/version, then POSTs an export wrapper. It reports applied,
skipped-unknown, skipped-invalid and warning counts and reloads. The backend
normalizes supported fields and commits their accepted subset in a transaction;
absent fields are retained, while unknown/invalid fields can be skipped. This
is different from complete preview/validation and explicit native draft apply.
No donor import is executed by this audit.

## Delivered native transfer remains separate

### Shared command normalization and commit boundary

A focused trace of `ui/cmd/settings_portability.php` adds three fake-import
groups to the declaration/package audit. Accepted fields commit while invalid
and unknown fields are reported; boolean false is retained and a decimal numeric
input to the integer normalizer is truncated. Null normalizes to blank for a
string field, distinct from an absent setting that is retained.

Global import commits before reloading general settings into globals. When that
reload was made to throw in the isolated fixture, the import threw after COMMIT
and did not attempt rollback. The outer handler's generic failure text saying
existing settings did not change therefore cannot describe every post-commit
failure. This is a bounded injected failure, not evidence that production reload
normally fails. It does not invalidate rollback for failures before commit.

The fixture extracted donor function definitions and used fake database,
setting persistence and version-file functions. No real database transaction,
file read/write, stored setting, credential or runtime service was accessed.
External `chevo-web-portability-command-contract` retains the pinned source hash
and `import-results.json`. Native transfer behavior is unchanged; complete
mapping/recovery and independent/native/browser acceptance remain open.

This shared command is the 32nd distinct file in the focused 41-file
command-support trace series. That count does not certify all operations in
these files or finish the overall donor audit.

`settings-transfer.js` accepts CHIM4-settings/version 1 with globals or profiles
scope. Native globals import applies to visible drafts before explicit Save;
profile import creates a new profile with explicit connector mappings. Its
256-KiB file bound, credential exclusions and inheritance semantics remain.
The connector picker follow-up is documented in
`settings-transfer-connectors.md`. That implementation is not a converter for
any of the three donor packages.

Player and Narration package import/export remain missing donor actions. Global
package compatibility also remains missing despite the supported native global
format. A future converter needs a field-by-field consumer-backed mapping,
explicit retained/unsupported data report, actor/playthrough/narrator ownership,
prompt validation, local reference mapping, missing/null/blank/zero semantics,
bounded preview and recovery. Preserve the pending preset, default-profile,
prompt-authoring, lock and Background Life decisions rather than inventing
those consumers through an importer.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-donor-settings-packages` in CHIM.
Source extraction finds exactly 19/33/57 declared settings and nine prompt keys;
the two reference shapes are source-inspected. Four pure existing-decoder
checks confirm donor-package refusal and preservation of deliberate blank
guidance in native format. No API mutation, download, file-dialog/browser
interaction, donor corpus replay, provider, worker or game acceptance occurred.
No product code, test/dependency, production deployment or merge changes.

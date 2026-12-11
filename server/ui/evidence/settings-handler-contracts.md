# Profiles and Global Settings handler contracts

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/api/chim_profile_manager.php`,
`ui/api/chim_global_settings.php` and `ui/api/chim_settings_presets.php`
through their shared catalogs/helpers. No endpoint or preset storage is loaded.

## Classic Global Settings full-form save

The same pinned donor's `ui/global_settings.php` has a separate POST Save All
path. It iterates the complete section catalog and paired connector toggles,
writing false for omitted booleans and blank strings for omitted other fields.
It then writes normalized prompt-context selections and unconditionally writes
`FEATURES@MEMORY_EMBEDDING@AUTO_CREATE_SUMMARYS` as true. That compatibility
write is not evidence of a requested native memory-worker activation.

The page normalizer uses a strict case-sensitive true allowlist but permissive
numeric casts: invalid numeric text becomes zero, decimals truncate for integer
fields, and blank/null numeric inputs remain blank strings. These are legacy
form semantics, not native typed-validation or JSON-import normalization rules.

Setter refusals set an overall failure flag but do not stop later writes.
Only total success reloads globals and redirects to the saved marker; the
inspected handler has no transaction spanning all setter calls. Transitive
setter behavior and failure recovery were not exercised. Native Save All keeps
its changed-key conditional requests and per-row partial-success reporting;
no omitted-value overwrite or forced compatibility flag is introduced.

Four pure normalizer groups and three extracted fake-setter loop groups passed,
covering types/blank handling, omitted writes, the forced compatibility value
and continued writes after an initial refusal. Synthetic catalogs were used;
no actual settings, globals reload, memory worker or bootstrap ran. External
`chevo-web-global-form-normalization` retains the pinned hash, exact normalizer,
`results.json` and `save-results.json`. Browser/consumer/recovery acceptance and
independent review remain open. Documentation only; no merge or deployment.

## Declared fields versus transfer packages

[`donor-settings-editor-fields.csv`](donor-settings-editor-fields.csv) records
156 named declarations/options with source-line witnesses:

| Surface | Rows |
| --- | ---: |
| Shared global catalog | 71 |
| Profile metadata catalog | 28 |
| Profile connector catalog | 8 |
| Prompt context selection options | 44 |
| Profile core response fields, including identity | 5 |

The first three sets come from the shared settings catalog; context options
come from `lib/settings.php`, and core fields from the profile handler. Four
global tabs organize those declarations. Fourteen profile metadata keys are
marked copyable. The manifest records declared types/ranges/enumerations,
defaults, multiselect schema references, connector kinds, action metadata and
exact global package-key overlap, not saved values or approved native mappings.

The earlier transfer manifest has 57 global package keys. Only 55 are exact
matches with the 71 shared global declarations: 16 editor declarations are not
package keys, while authored knowledge and the prompt-context container occur
in the package separately. Therefore the package manifest cannot substitute for
the editor inventory. A matching key does not establish type or runtime parity.

This is not a closed editor-field denominator. Profile details also build an
override catalog from managed settings, STT/ITT keys and stored general-setting
rows. Unknown stored keys can enter with inferred boolean/integer/string types;
explicit nonoverrideable keys, select-multiple definitions and authored knowledge
are excluded. Metadata-reserved keys are then removed from the extra sections.
Multiselect choices also depend on the configuration schema. Classic PHP pages,
dynamic options, inheritance and consumers still require individual traversal.
No native arbitrary-key editor or legacy row import is authorized by this list.
The later `settings-native-crosswalk.md` checks exact native name acceptance
and stored profile columns for all 156 identities. Rejected legacy names do not
prove that similarly purposed canonical controls are absent.

## Verified handler boundaries

| Operation | Donor behavior | Native port boundary |
| --- | --- | --- |
| Global field description/read | Shared catalog plus current general settings, labels, connector choices and prompt-context options. | Native ConfigManager definitions/scopes remain authoritative; do not fabricate matching runtime settings from legacy names. |
| Global POST | Normalizes and calls the general-setting writer for submitted fields in sequence, then separately handles supplied prompt-context options. The handler does not wrap the entire operation in a transaction. | Native dirty-only, expected-value saves and explicit partial outcomes remain in place; no donor coercion or atomicity promise is copied. |
| Profile list/detail | Returns profiles, connector choices, preset catalog, core fields, metadata and extra override sections. | Existing native paged lists, stable local IDs and explicit off-page choices remain; the donor response is not a native schema. |
| Profile save | Builds one core/metadata update; omitted slot becomes null and default_npc is submitted as zero. Omitted prompt/metadata use saved values. Supplied metadata replaces the whole container passed to the update helper. | Preserve dirty-only native updates and guarded per-setting changes. Do not clear slots or unknown metadata as a side effect of saving another field. |
| Default promotion | After the update, a requested default calls the promotion helper; its return value is not checked by this save helper before returning detail. | A stored display flag is not proof of a configured gameplay default change; the existing runtime-default decision remains pending. |
| Create/Delete | Creates a profile or delegates deletion to the legacy profile store. | Native create and user-selected reference/default deletion guards are already documented separately; assignment-clearing legacy behavior is not restored. |
| Copy setting | Only the shared catalog's 14 copyable metadata keys are permitted by this handler. | Native reviewed copy supports native profile-scoped settings with its own digest, caps and atomic apply. It does not establish a mapping for every donor copyable key. See `profile-setting-copy.md`. |
| Profile presets | Apply, save-new, overwrite, export and import operate through separate preset storage/snapshots; import is capped at 256 KiB by the handler. | These are distinct from whole-profile native transfer and remain covered by the pending preset scope decision. |
| Global presets | GET prepares storage and reads the catalog. Apply normalizes global settings/context options and dispatches profile updates inside its managed transaction. The profile helper iterates all saved profiles, writing managed metadata values and defaults. | A global-only draft package would not implement this batch behavior. Native storage, supported fields, profile targets, revision review and recovery must be settled before exposing Apply. |
| Clear Reanimation Status | The classic Global Settings page posts a separate action that removes the legacy reanimation metadata key and strips three zombie-text variants from all matching NPC core biographies. | This is a bulk NPC mutation, not saving a tracking checkbox. No matching native tracking/reset API is verified; the user was asked to retain the explicit owner blocker or prepare a separate plan. No native biographies are altered. |

Preset storage helpers read schema SQL and execute it. Their GET/catalog paths
are not assumed read-only. No preset helper, schema SQL, transaction or database
writer was executed in this audit.

The clear-status branch is source-inspected in `ui/global_settings.php`, lines
358–378; the shared catalog's `clear_reanimation` action metadata leads to that
separate button. This action remains in scope as an explicit native ownership
and recovery blocker, rather than silently disappearing from a scalar manifest.

## Exact-function evidence

Controller artifacts: `artifacts/chevo-web-settings-handler-contracts/` outside Git.
Seven sources are pinned/fingerprinted. Seven functions are extracted using PHP
tokens, retaining exact source bytes and per-function fingerprints. The shared
static catalog is replayed directly under PHP without its database extension.

28 assertions verify declaration counts/tabs/copyable keys and selected helper
behavior with synthetic storage/schema/promotion functions:

- Boolean text outside the accepted set coerces to false; numeric fractional
  integers/connectors truncate; numeric ranges clamp; invalid scalar/enumeration
  inputs refuse. A URL-typed field's normalizer alone does not check HTTP scheme.
- Dynamic override candidates include synthetic stored unknown keys with type
  inference, STT/ITT candidates and selector transformations; each excluded-key
  case is checked separately.
- Profile save submits omitted-slot/default values as above, retains omitted
  prompt/metadata, omits untouched connectors, replaces supplied metadata and
  returns detail when the synthetic promotion helper reports failure.

The fake profile store records helper calls; these observations are not proof
of real persistence, promotion failure or runtime effect. Preset/global POST
behavior above is source inspection, not a successful write/rollback test.
The 156-row manifest checks unique scope/section/key identities, exact source
witnesses and the 55/16/2 package comparison. No current settings, credentials,
profiles, configuration files, database or providers are read by the replay.

The authorized fallback was used while the UI worker was quota-limited. This
change contains documentation/manifests only. No product code, repository tests,
dependencies, runtime settings, worker, production deployment, merge or game/rig
test changes. Full native field mapping, dynamic dependencies, preset/default
decisions, independent review, browser acceptance and target integration remain
open.

Base: draft #207, `b3cd64c44cab19cd352c394d1f7bd42c0c68f5b6`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.

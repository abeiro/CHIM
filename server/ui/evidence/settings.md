# Profiles and Global Settings evidence

Donor Player/Narration/Global JSON packages are distinct from the supported
native settings format. `donor-settings-packages.md` and its field manifest
record that compatibility gap, including the standalone JavaScript omitted by
the original inventory. Native transfer delivery is not donor-file acceptance.
The separate `settings-handler-contracts.md` and
`donor-settings-editor-fields.csv` trace the shared editor catalogs, dynamic
override dependencies and save/preset handlers. Package keys do not enumerate
all editor fields, and neither manifest establishes native field parity.

## Source and scope

- Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
- Dependency: shell/NPC draft PR #109 at `8a88fb914b41ca08ae8cdbada60612bd30c741ed`.
- Settings changes are UI-only. No gameplay, memory worker, schema, provider or deployment changes.
- Existing editor routes remain available; dedicated pages use the released Twig shell.

## Checks performed

- PHP lint passed for the changed UI front controller.
- JavaScript syntax checks passed for both settings scripts.
- Both Twig pages and settings assets returned HTTP 200 at the root,
  `/chevo`, and `/review/nested` installation paths. Responses used the matching
  installation prefix and did not load the generic editor script simultaneously.
- Existing profile editor responses still loaded their generic client.
- An isolated PostgreSQL database applied all 52 existing migrations.
  Fresh disposable records were edited through the real CHIM 4 API.
- API checks passed for global inheritance, explicit profile zero override,
  reload, preservation of an untouched setting, rejection of a stale revision,
  and revert to the global value.
- All four profile chat slots passed override, reload and revert checks.
  Explicit false, STT Off (`0`), and blank roleplay guidance persisted exactly.
- Focused probes ran the exact draft/save binding functions: inherited inactive
  values caused no write, a three-row save reported one success and two failures,
  successful drafts became clean, refused drafts survived, and an unknown write
  outcome could not be retried. An independent draft remained dirty.
  These probes used small form doubles; they are not DOM or browser tests.
- Transfer decoder checks passed preservation of false, zero, blank and inherit,
  rejection of unknown/credential keys, types/ranges/enums, profile scope and
  connector shape. The real isolated API created and reloaded a transferred
  profile with its prompt and zero override intact, without copying a slot.
  File picker, remapping dialog, download and full browser transfer remain unverified.

No real provider was called. Readiness means stored configuration validation;
it does not prove provider connectivity, credit, voice or model availability.

## Remaining acceptance

The available Windows browser cannot be automated because its Computer Use
URL-policy enforcement is unsupported. No branch screenshots were captured.
Comparison at 1440/768/390 pixels, real keyboard and browser Back/reload behavior,
unsaved-navigation prompts, and the complete rendered save flow are unverified.
Historical donor screenshots were inspected as references only.

The donor's preset/delete/provider-test dialogs and all
remaining delivery slices are still tracked work, not accepted exceptions.
No destructive action was added or tested. No production records, keys, game
state or deployment were changed. Public evidence contains no private records.

# Copy one saved profile setting

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/api/chim_profile_manager.php` operation `copy_setting` (lines 213–229).
It copies one allowed key from saved source metadata to all other profiles;
source absence removes that override. It is separate from presets, connectors,
whole-profile Clone and any change to the default profile.

## Separate full-form save-and-copy path

The same pinned donor's `ui/core/core_profiles.php` also accepts
`sync_profile_setting` on a profile update, with `sync_diary_prompt` as a legacy
fallback. It allowlists the requested key, saves the source form first, then
sets/removes that metadata key in every profile. A failed bulk update reports
that the source was saved but copying failed. This handler has no surrounding
transaction covering both operations. It is separate from the saved-source API
operation above; native reviewed copy does not silently save an unsaved form.

Both donor create/update visual-metadata merges remove blank/null scalar keys,
preserve explicit zero/false, strip blank/null/checkbox sentinels from arrays,
reindex retained array values and preserve unrelated valid base metadata.
Malformed base JSON instead falls back to an empty map before merging. Native
explicit blank overrides remain supported; this legacy whole-form behavior is
not an import normalization rule or permission to discard unknown metadata.

Six exact extracted-block groups passed, exercising the three cases above in
both create and update merges. External `chevo-web-profile-metadata-merge`
retains the pinned source hash, both blocks and `results.json`. No actual profile
save, copy, database or bootstrap ran. Full transitive save/copy recovery and
browser acceptance were not tested by these pure checks. The native reviewed
transaction below remains unchanged; independent review is still open.

## Backend contract

- POST `/api/v1/edit/profile/{id}/settings/{key}/copy/preview` with `{}`
  returns the saved source, canonical `setting`, proposed `copy` presence/value,
  all destination IDs/labels and stored override status, metadata revision
  witnesses, and `preview_digest`. Unsaved browser edits are not read.
- POST the same path without `/preview`, with `{preview_digest}`, applies only
  that unchanged reviewed set. The result reports source ID, canonical setting,
  destination count and number of changed rows. No destinations is a 409.
- Only ConfigManager keys supporting profile scope are accepted. Aliases resolve
  through the existing normalizer. Connector columns, prompt, slots, arbitrary
  metadata keys, NPC overrides and file settings are outside this action.
- Copying inheritance removes only that key and its aliases; it does not stamp
  the source's effective global value into other profiles. Explicit false, zero
  and blank remain present. Valid legacy words are normalized to the runtime
  value, shown separately in `copy`. Invalid saved source values are refused.
- Unrelated metadata, unknown legacy keys/aliases, all core columns, assigned
  NPCs/rules and the source record are retained. Malformed metadata/settings
  containers are refused instead of repaired by a bulk action.
- All profiles, including the source, count toward the 2,000-row cap. Metadata
  plus labels are bounded to 4 MiB before fetching; no partial set is returned.
- Preview reads one snapshot. Apply excludes concurrent authoring while checking
  source/destination metadata revisions, labels and the full profile ID set,
  then writes only changed metadata in one transaction. A stale set or any later
  write failure changes nothing. Unrelated prompt/connector edits are retained;
  they are not part of the metadata review witness.
- Responses are `no-store`. Only POST, the exact paths/body properties, and no
  query filters are accepted. Existing local access and 1 MiB request limits
  apply. This introduces no schema, worker or gameplay code changes.

## Verification and limits

42 isolated PostgreSQL checks passed: read-only preview, false/zero/blank,
source absence, normalization, invalid/malformed source/target refusal, unrelated
metadata/core preservation, managed-entity refresh, stale source/destination
changes and profile additions/deletions, rollback on a later destination error,
real concurrent INSERT/UPDATE/DELETE exclusion, 2,000/2,001 boundaries and both
metadata/label byte limits. The complete 2,000-profile apply took 129.59 ms in
that isolated local fixture; this is not a production benchmark.

SQLite copy retained false and unrelated metadata. Sixteen HTTP checks passed
for preview, malformed inputs, scope/key/ID/method/path/query refusals, wrong
digests, no-store and nested paths. The shared fixture profiles were unchanged.
Existing edit/NPC/config tests passed: 96 tests, 645 assertions. PHP lint and diff
checks passed. New probes remain outside the repository; no new test harness or
product dependency was added.

The dedicated UI is pending. No browser interaction, production deployment,
provider call, worker execution or native-game verification is claimed. Preset
and default-profile choices remain separate pending decisions.

## Dedicated profile control

Every profile-scoped setting now offers Copy to all profiles. The dialog reads
saved source state afresh and keeps the current source draft, including unsaved
name/prompt/setting edits. It distinguishes inheritance from explicit false,
zero and blank, and pages the complete destination set in groups of 50.
Destination links open in another tab. Labels and override values render as
literal text; invalid saved destination values are marked for replacement.

A checkbox and Copy reviewed setting button confirm the entire batch. Apply
sends only the reviewed digest; it excludes the source profile. Pending apply
blocks duplicate submissions, Cancel and Escape. Success is one-use and leaves
the source draft intact. A known refusal requires a fresh review and renewed
confirmation. Unknown or incomplete apply results block all copy actions until
reload, retain a visible notice and protect navigation. Closing a read review
aborts it and ignores late results. The controller retires the dialog on disposal.
Global settings do not receive this profile-only action.

Validation used an external DOM simulator with the full settings source and
live read-only API previews. Ten scenarios covered saved inheritance versus a
dirty source draft, 53-row paging, literal labels and exact blank/false display,
explicit value variants, exact apply payload, confirmation, duplicate suppression,
pending Cancel/Escape, success, stale refusal/review, read cancellation/failure,
unknown/incomplete write results, navigation and global exclusion. Apply answers
were mocked; these simulations did not write the shared fixture profiles.
The existing exact binding-function regression passed inheritance, partial-save,
stale/unknown and independent-draft checks. Twelve HTTP asset routes and the
sixteen backend read/refusal checks passed; JavaScript syntax and diff checks
passed. New test dependencies/probes remain outside the product repository.

No browser automation tool is currently available. Real focus, keyboard,
responsive layout, confirmation and successful browser-to-database apply remain
unverified. No screenshots, deployment, provider call, worker execution, merge
or native-game claim. Claude remains quota-limited; this slice used the
user-authorized Codex fallback.

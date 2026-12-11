# Profile transfer source identity

Export and Clone now capture the selected profile ID before reading saved data.
They require a native positive integer ID within the database range and refuse
a fresh profile whose returned ID differs or is malformed. Settings are read
from that same captured path only after the profile identity check passes.
Refusal produces no download, clone dialog, connector reads or create request.

This closes a transfer-specific gap left after ordinary profile read/save
identity guards: previously an incorrect fresh record could become the export
or clone source. It does not add an atomic multi-read snapshot or an owner ID
to the settings response; concurrent settings changes remain possible. Creation
acknowledgment and broader transfer schema semantics are separate contracts.

Validation: 14 full-module simulated DOM/API groups passed, covering Export and
Clone refusal for six malformed/wrong identities and valid exports with stable
or changed in-memory record identity. All 11 existing connector-picker DOM
groups passed, plus JavaScript syntax and diff checks. External
`chevo-web-profile-transfer-identity/results.json` retains focused evidence.
No browser, native write, provider, merge or deployment ran. Independent review,
browser acceptance and target integration remain open. The authorized Codex
fallback was used while the UI worker remained unavailable.

## Creation acknowledgment

Import/Clone creation now also requires a positive native ID within the database
range and exact returned name, prompt and six submitted connector fields,
including explicit nulls. A missing or mismatched field is an unknown outcome:
the existing dialog retains its draft and disables retries, with no success link.
This does not prove server rollback or add an idempotency key. Metadata/settings
acknowledgment provenance and atomic snapshots remain separate limitations.

Fourteen additional simulated full-module groups passed: six malformed response
cases for each of Import and Clone, plus matching success for both. All 11 picker
regressions passed with their successful-create fixture updated to return the
full submitted native record rather than an ID-only stub. Syntax/diff checks
passed. Evidence is in `chevo-web-profile-transfer-acknowledgment`; no native
creation or browser test ran. Independent review and integration remain open.

A later isolated native probe verified create/read serialization: typed ID,
literal label/prompt, six explicit null connector fields and blank settings
metadata matched the submitted values. It used the existing schema fixture in
the guarded isolated database and dropped its owned schema in finally. Shared
profile count remained unchanged. Three relevant backend files matched current
source after CRLF normalization. Evidence:
`chevo-web-profile-transfer-native/results.json`. This is EntityEditor/database
proof, not an HTTP/browser create or a concurrent multi-read snapshot test.

Creation acknowledgment now compares the complete submitted behavior-override
object structurally, including nested values, explicit nulls and array order.
Object-key order is ignored so database JSON ordering does not cause a false
failure. Missing/changed/extra overrides use the same unknown-outcome guard;
this verifies returned values, not transactional or concurrent provenance.

Ten full-module simulated Import/Clone groups passed for metadata loss, changed
false, extra/missing overrides and reordered-key success. Five exact comparison
cases cover nested values, arrays, null presence and types. The preceding 14
acknowledgment and 11 picker groups still pass, as do syntax/diff checks.
Evidence: `chevo-web-profile-transfer-overrides/results.json`. No native write,
browser, merge or deployment ran for this follow-up; review/integration stay open.

An isolated native empty-map probe confirmed PHP returns `metadata.settings`
as `[]` for no overrides. The acknowledgment guard normalizes only an empty
array at this map root to `{}`; nested array/object distinctions remain strict.
Eight additional Import/Clone DOM groups accept both empty representations and
refuse null/nonempty arrays. The earlier 40 checks still pass. The native probe
used an owned temporary schema, dropped it in finally and preserved shared
profile count. Evidence: `chevo-web-profile-transfer-native/empty-results.json`
and `chevo-web-profile-transfer-empty/results.json`. This corrects the initial
guard's false unknown outcome for empty profiles; no browser proof is implied.

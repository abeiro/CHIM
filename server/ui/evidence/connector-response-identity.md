# Connector read/save identity

The shared LLM, TTS, STT and ITT form now checks response identity before
displaying a loaded connector or adopting a successful save. Native connector
IDs are positive 32-bit integers. A loaded/updated record must match the
requested ID; a created record must provide a valid generated ID.

Previously a successful update reply naming a different ID replaced the form's
write target. A reply with an item but no ID assigned `undefined` to that target;
the next save used POST instead of PATCH. Both faults were reproduced against
the full original module with simulated replies: PATCH `/1` then PATCH `/2`,
and PATCH `/1` then POST to the collection. This is client fault-injection
evidence, not a claim that native endpoints naturally returned those replies.

The checks run before changing the saved identity, clearing the draft or
announcing success. Malformed write replies enter the existing unknown-outcome
state: the draft remains available, subsequent writes are blocked and unload
protection remains. A bad initial read shows an error without presenting that
record or requesting its readiness. Valid saves retain their dirty-only payload
and normal saved-record link. Known 4xx refusals remain editable.

## Verification

On 2026-11-14:

- Sixteen full-module simulated-DOM groups passed across all four connector
  families, including wrong/missing/string/zero/negative/fractional/overflowing
  reply IDs, no retargeting or duplicate creation, retained drafts and blocked
  retries, matching updates, valid/invalid creation, known refusal and early
  refusal of an out-of-domain requested ID.
- Four real read-only native `_schema` requests confirmed generated integer ID
  fields. No connector values or key material were read for these checks.
- JavaScript syntax and whitespace checks passed. No backend, dependencies or
  repository tests changed. Other connector actions retain their prior evidence;
  these checks specifically cover ordinary read/save identity handling.

Controller artifacts: `chevo-web-connector-response-identity/before-results.json`,
`dom-results.json` and `native-schema-results.json`, outside Git.
The DOM schema/API were simulated; no real connector was written or deleted.
Browser/visual acceptance, independent review and provider/gameplay behavior
remain unverified. Codex fallback was authorized while the UI worker was
quota-limited. No provider, worker, migration, production deployment or merge.

Base: draft #219, `49a9f3e2d6c9c8b5b4f8750c6c70e12debcb0456`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.

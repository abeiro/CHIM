# Profile connector test API

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
`ui/api/profile_connector_tests.php` exposes separate plan and test actions,
reading action/type/ID from GET or POST. This trace does not execute its provider
tests or approve that request-method policy for native administration.

## Plan versus execution

The profile plan lists nine stored connector fields for every profile, including
Diary/Formatter/Fallback. It deduplicates jobs by connector family and ID across
fields/profiles. Empty fields are skipped, even when Standard is marked required.
It does not resolve native inherited effective routes. The global plan uses nine
legacy task routes with their separate enabled flags; shared IDs reuse one job.

Execution accepts one positive connector ID and LLM/TTS/ITT type. It loads the
connector and relevant key reference, then invokes the legacy driver. There is
no STT test branch in this API and no requirement that the ID remain in the
previously displayed plan. A plan is not an execution capability or revision
witness.

| Test | Actual donor work and success meaning |
| --- | --- |
| LLM | Asks for OK through the configured driver, loops over chunks up to an iteration count and closes the request. Any nonempty returned text qualifies; it does not compare the answer to OK or validate native structured dialogue. Captured warnings change pass to warn. |
| TTS | Translates a fixed test phrase, applies a narrator voice override, disables cache reuse and invokes legacy speech generation. A nonempty generated-file reference qualifies. It does not establish audible output, correct voice or native delivery. |
| ITT | Sends the bundled diagnostic sample image to the vision driver and requires nonempty descriptive text. It is neither a gallery mutation nor real scene acceptance. |

Provider work may incur costs and driver side effects. An iteration cap is not a
bounded end-to-end provider timeout. Complete driver logging/cache/cleanup and
client cancellation behavior remain outside these pure checks.

## Bounded evidence

Four extracted-helper groups passed with fake profiles/global values:

- Deduplication by type/ID retains nine slot rows per profile.
- A required but empty Standard field is skipped, not a failed provider job.
- Enabled global routes sharing an ID produce one job; disabled routes skip.
- Warning capture retains both returned content and warning detail.

External `chevo-web-connector-test-contract` retains the pinned source hash and
`pure-results.json`. No provider-test function, complete API/bootstrap, real
profile/key read, translation, audio generation or image read ran.

## Native prerequisite

Native `ConnectorReadiness` constructs wrappers for configuration validation and
explicitly does not run inference, transcription, vision or voice listing. Its
provider_tested=false result must remain distinct. Native voice preview is an
existing explicit audition with its own access/cleanup contract, not this bulk
test plan.

The existing provider-test owner contract must cover explicit user initiation,
saved connector/revision binding, bounded payload/time/cost, credential-safe
errors, cancellation/cleanup and honest per-capability result semantics. No
automatic page-load probes or billable bulk test is added. Independent review
and native/browser/game/heard-audio acceptance remain open. No merge or deploy.

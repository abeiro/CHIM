# Home recorded request outcomes

The pinned donor Home counts `audit_request.result = 'Ok'` against all requests
created in the last 24 hours, 72 hours, seven days and lifetime, then cycles the
card through those periods. CHIM 4's `core_llm_request_log` stores native stream
outcomes instead. `DatabaseLlmRequestRecorder::finished()` maps recorded errors
to failed; `statusOf()` maps completed/cancelled streams and otherwise failed.
New records begin running. The log has no playthrough identity.

Home now labels this LLM request completion, explicitly server-wide and recorded.
Completed/all-recorded is displayed with the native failed, cancelled, running
and unknown buckets. Missing log writes are outside the count; recorded running
does not prove a live request. Empty periods do not show an invented percentage.
The request-log writer, schema and runtime owner remain unchanged. The human
decision to block monetary totals pending currency provenance remains in force.

## Read and UI behavior

`RequestOutcomeReadDAO` executes four bounded-bucket aggregates in one read-only
snapshot, using one UTC creation-time cutoff and inclusive lower boundaries.
Future-created records are excluded from that cutoff, including lifetime.
Recent periods can use the existing creation-time index. Lifetime necessarily
counts all recorded rows; no prompts, response payloads, prices or usage are read.
Unknown status strings are grouped in SQL before serialization, so at most five
bucket rows per period reach PHP. PostgreSQL and SQLite are supported.

The API refuses query options, child paths and writes. Home reads once on load,
independent of active-playthrough resolution. Cycling uses the same verified
snapshot without more reads; Refresh explicitly replaces it. Invalid scope,
counts, sums, period boundaries or nested-period counts reject replacement.
Refresh failures retain prior counts and the selected period. Disposal aborts
and retires reads. No polling or provider request is added.

## Evidence

Controller artifacts: `artifacts/chevo-web-home-request-outcomes` in the CHIM
workspace; probes are external to the PR.

- 23 PostgreSQL/SQLite checks: 20,049 fixture rows, exact microsecond lower/upper
  boundaries, lifetime beyond 500, every status, unknown buckets, UTC offsets,
  empty periods and caller transaction preservation. All temporary log fields
  and shared public logs remained unchanged; the owned schema was dropped.
- Local aggregate time about 3.6 ms versus 1.1 ms for four equivalent plain
  counts on that fixture. These measurements are not a production benchmark.
- Eight rendered-Home DOM scenarios cover all periods, cached cycling, refresh,
  empty/error states, invalid metadata/counts, stale responses and disposal,
  plus a live nested native API read. DOM behavior is not browser proof.
- Fourteen HTTP checks cover root/nested mounts, exact served script, rejected
  options/paths and refused writes. Four changed PHP files lint clean; script
  syntax and diff checks pass.

Claude quota remains unavailable; the authorized Codex fallback was used.
Independent review and real-browser acceptance remain open. The recorded Windows
browser URL-policy gate is unchanged. No game, production deployment or merge.

## Other Home source boundaries checked

`AbstractMemory` can hold copied diary sources; it is not a diary-entry store or
audio-generation contract. No diary-entry store/API was found in the inspected
server entities, managers or API paths. `AbstractPhysicalObservation` records
item transfers/equipment changes and cannot supply Skyrim misc-stat counters.
`ContextEventType` accepts dialogue/location/actions/book/time/recall, with no
misc-stat or diary event. The donor's Skyrim Stats reads named values from
`conf_opts`; those keys have no verified native producer/current-state reader.
Those widgets still need their gameplay owner's persistence and read contracts;
this request-log projection does not invent them.

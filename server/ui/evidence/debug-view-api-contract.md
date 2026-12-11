# Debugger and AI View API contracts

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/api/chim_debugger.php`, `chim_debugger_logs.php` and
`chim_aiview.php`. The inspected handlers read legacy data and append diagnostic
logs; they do not invoke an external model or edit NPC metadata directly.

## Timing and file logs

The debugger selects at most 50 recent legacy log rows containing a timing marker,
parses AI/TTS seconds from their URL text, and averages only parseable rows. It
classifies total durations above two/five seconds as moderate/slow. This is a
sample of recorded legacy timings, not native request availability, a complete
latency aggregate or provider health. Zero is used when there are no samples.

The file reader exposes four fixed log categories, including prompt context and
model output; the web-server category searches several installation paths. It
caps requested line count at 2000, reads backward in chunks, cleans characters
and assigns severity by substring. The line cap is not a byte bound or a
redaction/retention policy. Native request-log dialogs and recorded Home status
do not supply this file reader.

## AI View identity and projection

AI View first tries a name, strips a bracketed suffix and picks the latest matching
NPC. Only if that fails does it try the supplied reference ID. It also logs
diagnostic queries and sample NPC names. It combines assigned-profile connector
labels, legacy override/default flags, biography fields, recent memory and an
affinity summary. Several legacy task flags and retired skills have different
native ownership/consumer semantics. Stored labels and a latest name match do not
establish active playthrough/actor identity.

Affinities normalize multiple legacy shapes, sort by absolute strength and report
positive/negative extremes. That display transform is not a native directed-pair
scope, relationship history or runtime observation producer. The separate native
NPC/relationship readers remain supported through their existing contracts.

## Bounded evidence

Five extracted groups passed with synthetic, memory-backed file inputs:

- Literal zero becomes empty in the cleaner's falsey fallback.
- BOM, null and carriage-return cleanup.
- A trailing newline consumes a tail slot before empty-line filtering.
- A 100,000-byte single-line fixture is not byte-bounded: final overlapping reads
  return 106,496 bytes in the fake-file probe.
- Affinity sorting/summary reflects absolute strengths and signed extremes.

No actual log, database row, NPC record or runtime file was read. Full handlers,
timing SQL and native projections were not exercised. External
`chevo-web-debug-view-contract` retains three pinned hashes and `pure-results.json`.

Native log/diagnostic ownership remains unresolved: an allowlisted byte-bounded,
redacted reader and honest timing provenance are required. AI View additionally
needs exact native identity/scope and explicit supported-field mapping. These
refine existing diagnostic and identity blockers rather than expose legacy paths
or synthesize empty success. Independent review and native/browser acceptance
remain open. Documentation only; no merge or deployment.

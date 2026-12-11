# Home dialogue word frequencies

Pinned donor `ui/home.php` selects the newest 10000 legacy chat lines, strips
parenthetical context and speaker prefixes, applies English stop words and
ASCII punctuation/lowercase/apostrophe rules, then shows the top 100 words.

CHIM 4 records structured text for dialogue, ambient dialogue and menu dialogue.
`DialogueEventRecorder` records player input as spoken and NPC replies as pending;
the simple native normalizers record game-played lines as spoken. The adapter
includes all recorded delivery states, matching Home's recorded-dialogue scope.
It does not relabel pending/cancelled lines as speech heard in game.

## Mapping and bounds

`DialogueWordsReadDAO` filters one existing timeline and the three dialogue types
before selecting its newest 10000 rows by recorded UTC, then ascending ID ties.
Only selected `payload.text` values reach PHP. The entire sample is preflighted
and read in one read-only snapshot; missing/non-text lines or more than 8 MiB
are refused. PostgreSQL and SQLite are supported. The API has no sample-size
option and does not fall back to another timeline.

`DialogueWordsRead` preserves the donor's English token/stop-word rules. Native
speaker names are separate fields and never enter analysis; removing a prefix
before a colon would discard real native dialogue, so that legacy cleanup is
omitted. Counts use every eligible token from the complete selected sample.
Numeric words remain string output. Count-descending/text-ascending sorting
makes the top-100 cutoff deterministic. Whole-sample refusals guard tokens over
256 bytes and vocabulary over 100000 distinct eligible words. No partial result
or silently smaller sample is returned. This is the donor's ASCII-oriented
analysis, not a new multilingual tokenizer.

No event writer, taxonomy, schema, worker or external dependency is changed.
Only frequencies and sample metadata leave the server, never full dialogue or
other payload fields. Home cloud rendering and count interactions use only this
frequency projection.

## Verification

External controller artifacts: `artifacts/chevo-web-home-dialogue-words` in CHIM.

- 30 PostgreSQL/SQLite checks use 10005 dialogue rows plus newer foreign and
  non-dialogue rows. Exactly the newest 10000 lines contribute 60000 eligible
  tokens. Oldest exclusions, all three types/delivery states, complete counts,
  top-100 ties, same-microsecond sample boundary, speaker/context removal,
  preserved text before colons and raw-sample exclusion pass.
- Missing/unknown/invalid scope, unsupported options, missing/non-text lines,
  oversized bytes/tokens/vocabulary, caller transactions and empty results are
  covered. Every temporary event field is restored, shared public events are
  unchanged and the owned schema is dropped. SQLite JSON extraction and numeric
  string words and the full 100000-word supported vocabulary pass.
- Fourteen HTTP checks cover root/nested mounts, exact scope and bounded shape,
  rejected options/paths and refused writes. All four changed PHP files lint
  clean; diff checks pass.
- The normal 10000-line aggregate took about 30 ms locally. The whole probe
  peaked around 108 MiB including fixture snapshots and oversized guard cases;
  neither figure is a production-scale benchmark. Timestamp sorting still uses
  the current native schema; no new runtime index is claimed.

Claude is quota-unavailable; the authorized Codex fallback was used. Independent
review, browser, concurrent-writer and game acceptance remain open.
The prior browser URL-policy gate is unchanged. No production deployment/merge.

## Cloud UI follow-up

The full-width Home widget reads the aggregate only after Home resolves one
valid active timeline. Missing/ambiguous scope disables reads. The widget checks
scope, sample metadata, complete top-100 shape, token shape, ordering, uniqueness
and count invariants before replacing either cloud or table. Refresh is manual;
failure retains prior verified results. A scope change clears prior results and
retires in-flight replies. Disposal aborts reads and cancels queued resize work.

The native SVG uses the donor's logarithmic frequency sizing, orange palette,
horizontal text and 500px presentation height. An elliptical spiral packs actual
SVG glyph rectangles with padding. A bounded search places any remaining word
below existing boxes; the viewBox includes all words. Pointer, focus, click and
Enter/Space display the occurrence count. Resize batches local layout without
another request and restores a focused word when it remains present. An
expandable table includes every displayed word/count and remains available if
glyph measurement fails. No external script or new dependency is introduced.
Exact donor layout and readability across real fonts/widths remain unverified.

External UI artifacts: `artifacts/chevo-web-home-dialogue-word-cloud` in CHIM.
Eleven rendered-Home DOM scenarios cover the 100-word measured-box packing,
viewBox inclusion, narrow reflow, pointer/focus/keyboard counts, no resize reads,
invalid results, scope races, explicit empty/error states, metric failure,
disposal and a live nested native read. Glyph metrics/focus are simulated;
these checks do not prove actual browser layout, overflow or keyboard behavior.
Twelve UI HTTP checks verify root/nested controls and exact served assets.
The existing 13 event-type and eight request-outcome DOM scenarios, plus 14
request-outcome HTTP checks pass. PHP lint, script syntax and diff checks pass.

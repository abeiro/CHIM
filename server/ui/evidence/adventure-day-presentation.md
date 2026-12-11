# Adventure day people and locations

Calendar day records now project native participant identities and location IDs
alongside stored narrative. The UI displays current labels and groups consecutive
records by location identity within each page. It preserves chronological event
order and separate visits to the same location; it does not combine pages into
a frozen history or claim historical names.

## Contract and bounds

- Month counts and day event selection/window/paging remain unchanged.
- SQL projects at most the first 12 participant entries per event, with total
  entry count, availability and truncation. It projects only stable character ID,
  strict player flag and role. Arbitrary supplied names, runtime IDs and other
  participant metadata never reach application rows or responses. Scalar and
  unresolved entries remain explicit unresolved previews in their original order.
- IDs remain exact strings. Missing NPCs and references outside the catalog's
  signed 32-bit key range retain their IDs without an invalid lookup. Invalid,
  fractional or overflowing identities become null; no runtime-ID resolution or
  actor creation occurs. Player labels use the strict native player flag.
- Unique NPC references are resolved in batches of at most 500 keys; a maximum
  100-event page has at most 1200 preview references and three NPC reads. Location
  labels need at most one batch of 100 keys. No per-event name queries.
- Location IDs come from the scoped events. Names are returned only for shared
  catalog locations or those owned by the selected playthrough. Missing or
  foreign-playthrough locations retain their recorded IDs with no name.
- Current labels are marked `label_source=current_catalog`; name previews stop
  at 255 Unicode characters and roles at 64, with explicit truncation flags.
  All catalog reads share the original own read-only snapshot. No producer,
  worker, schema, index or dependency changes.
- UI labels, roles and fallback IDs are escaped. Missing lists, unresolved people,
  absent names and preview limits are visible. Consecutive location headings are
  page-local; each new page starts its own heading. Raw native times and recorded
  offset timestamps remain as before. Full downloads and donor-only event
  producers remain unfinished.

## Evidence, 2026-11-14

- 2141 PostgreSQL/SQLite assertions, including the prior month/day checks, plus
  ordered 12-of-15 people previews, strict player typing, unresolved/scalar input,
  ignored supplied names/private participant fields, missing/oversized/fractional/
  overflow IDs, current catalog renames, role/name Unicode bounds, nonarray list
  availability, shared/owned/foreign/missing locations, and a 100-event page with
  1200 distinct named participants. Complete owned event/catalog rows stayed
  unchanged during reads; owned PostgreSQL schema dropped and SQLite closed.
- That 1200-reference fixture read took about 6.79 ms on PostgreSQL and 4.17 ms
  on SQLite. These local fixture observations do not establish production capacity;
  JSON projection still processes stored source arrays and day counts still scan
  their selected range. Labels add bounded batch reads to each day request.
- 25 simulated DOM groups cover the preceding calendar behavior plus escaped
  names/roles, consecutive visit grouping, missing lists/locations, exact large
  references, explicit shortening and malformed provenance/presentation refusal.
- 15 real isolated HTTP/composed DOM groups verify actual PHP/Twig/assets and
  both clocks against the real read API at three mount prefixes. JavaScript
  syntax, changed PHP lint and diff checks pass. Existing editor suite run.

Scratch probes/results: `artifacts/chevo-web-adventure-day-presentation/` outside
Git. No new repository tests or dependencies. No provider calls, game tests or
production deployment. The user-authorized implementation fallback remains in
effect while the UI worker is quota-limited; no independent review is claimed.
Windows browser tooling remains policy-blocked, so simulated DOM/HTTP checks do
not prove visual layout, keyboard behavior or real browser navigation.

Base: calendar UI draft #196, `4bd2c8e8c088e746cb7f7effefe113c917d37ee3`.
Latest fetched unstable remains `3a810f24c20d745774271be85e75f4a095bc5e44`.
Target integration remains unverified; no collaborator branch/runtime was changed.

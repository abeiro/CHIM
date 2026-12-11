# Event Log ordering

The Event Log previously requested `order=-gamets`. The generic editor then
used ascending IDs for equal game timestamps, so an older event could appear
before a newer event on the same game moment's pages.

Pinned donor HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`
uses `gamets DESC, ts DESC, localts DESC, rowid DESC` in both the initial
`ui/events-memories.php` query and the paginated `ui/api/eventlog.php` read.
Its incremental row-ID window is a separate monitoring operation, not delivered
by this change.

The native UI now opts into `/edit/context-event?event_order=log`. It orders
`gamets`, `gametm`, `recorded_at`, then unique `id`, all descending, in the
database before offset/limit. These are native clocks, not a claim that donor
ts/localts or row identities have been imported or are interchangeable.
The UI explains that order and retains its explicit playthrough, search, exact
type and page navigation. It preserves the server's returned order.

The option accepts only `log` on context-event lists and refuses combination
with `order`, including an explicitly blank order. Other entities/values and
array input are refused. Omission preserves the generic ascending-key default;
explicit generic column ordering still uses its existing ascending-key ties.
Count predicates, page limits, scope, event eligibility, data projection,
runtime history selection and producers are unchanged. No schema/index is added.

The affected UI reads 50 events per page. It already counts and sorts matching
rows in the database. This adds native clock tie-breaks to that read. The first
sort keys match the existing scoped game-time index; planner choice and the
cost of arbitrarily large equal-time groups are not established. Fixture checks verify
query behavior, not production capacity or a benchmark.

## Verification

Controller artifacts: `artifacts/chevo-web-event-log-order/` outside Git.

- 53 database assertions across an owned PostgreSQL schema and in-memory SQLite:
  each sort key, microsecond recorded-time differences, negative game clocks,
  ten seven-row pages, no duplicate/omitted fixture rows, end offset,
  search/type/scope composition, another playthrough, invalid options and
  unchanged generic ordering. Complete fixture event rows remain unchanged;
  the owned PostgreSQL schema is dropped afterwards.
- 12 exact-script simulated DOM groups: three installation prefixes,
  scoped/filter/page requests, server order, escaped payload, navigation,
  no-active/invalid-scope no-read behavior and foreign-scope refusal.
- 18 read-only isolated HTTP checks: real Twig pages and exact JavaScript at
  root/two nested prefixes, accepted log ordering and 400 refusals.
- Existing editor suite: 19 tests, 378 assertions. Changed PHP lint,
  JavaScript syntax and whitespace checks pass. No repository test/dependency
  files are added.

The authorized fallback was used while the UI worker was quota-limited. These
checks do not establish real-browser/visual/keyboard acceptance or independent
review. No provider, worker, game/rig test, production deployment or merge.
Native text-only search is retained; donor search attribution is clarified in
`event-log-filter-contract.md`. Live monitoring, persisted hide rules and
deletion remain separate incomplete operations.

Base: draft #202, `87e669008781b4c959d7cdb7b94015ddbb95cc0c`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.
Target integration remains unverified; this changes only the editor read order
and its Event Log client, preserving runtime ownership.

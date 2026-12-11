# Event Log display filters, monitoring and mutation boundaries

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This follows the Event Log order/page slices with exact helper and API-query
replay. It does not implement polling, display preferences or event mutation.

## Display filtering

`lib/eventlog_helper.php` defines 25 fixed excluded legacy type strings. The
page combines them with a saved hidden-type list before grouping, counts and
paging. The Hide selector lists remaining types; each saved hidden type gets a
Show control. Clear Hidden is also handled by the page's URL builder/GET branch.
An exact selected type does not override the fixed exclusions.

`chim_eventlog_hidden_types` is one `conf_opts` key, with no actor or
playthrough scope. Reads accept JSON or a comma-separated fallback. Values are
trimmed and deduplicated case-sensitively. Save replaces a JSON list; clearing
deletes the saved key. The helper supplies no expected-value/revision guard.
The page changes this display preference through GET requests and redirects.
Those legacy writes are not a native administration API.

The API only loads saved exclusions when `use_saved_filters` is enabled.
Its explicit `event_types` list instead replaces the ordinary fixed/saved
exclusion predicate; this supports another caller and must not be mistaken for
the visible web Hide operation. `event_type` adds an exact match within the
ordinary exclusions. The three operations have different meanings.

Native event-type counts currently cover the complete selected playthrough;
the Event Log's exact-type input is an inclusion filter. Neither implements
the donor's shared saved exclusions. Do not copy legacy type strings onto
native event names or alter AI history eligibility to hide display rows.
A user choice was requested between a server-wide UI preference API, browser-
local per-playthrough preferences and retaining an explicit owner blocker.
No unanswered choice is treated as authorization to create a store.

The pinned Event Log page calls `print_array_as_table` from
`lib/misc_ui_functions.php`. That table path does not establish a free-text
or full-payload search control. The separate data-table initializer targets
`npc_table`. Native text-only search remains available, but the prior ledger's
generic payload-search gap is not verified as a donor Event Log requirement.
This corrects that scoped attribution; it does not waive other donor searches.

## Monitoring

The page's Auto Refresh / Stop Live control polls every five seconds and moves
to page one when enabled from another page. It tracks the highest row ID and
requests `since_rowid` with saved display filters enabled. The API first selects
an ascending-ID window, then orders that window by descending game/timestamp/
local-time/ID for presentation. A `since_gamets` query takes precedence if both
cursor modes are supplied. Non-incremental calls use ordinary offset paging.

Native first-page refresh and game-time sorting do not provide this cursor
contract. A native monitor still needs an explicit initial boundary, bounded
draining, late-commit/backdated-event behavior, retained/deleted cursor behavior,
filter/scope changes, error recovery and cancellation. No poller or live badge
is added here, and no gameplay cursor, worker or history query is changed.

### Native cursor transaction probe

On 2026-11-14, seven checks passed with independent real transactions in a
guarded disposable UTF8 schema. The synthetic event table used a generated
bigint ID, playthrough UUID and game timestamp; no native endpoint or shared
application event rows were exercised. A lower ID was allocated in an open
transaction, a higher ID committed and advanced the reader's watermark, then
the lower ID committed. A strict `id > watermark` read missed that row. ID
allocation is not commit order; the donor cursor algorithm does not establish
lossless delivery under that sequence either.

The same probe verified that a newer ID with an older game timestamp is missed
by a newest-game-time page but found by the ID window; deleting the watermark
row does not itself invalidate a numerical cursor; and explicit playthrough
filtering excludes another timeline's higher IDs. Gaps in global IDs are not
proof of lost selected-playthrough rows.

The existing generic native list has offset paging and exact scalar filters;
it does not provide the verified monitor cursor contract. A pending user choice
is whether to implement donor-style best-effort monitoring with late-commit
limits stated explicitly, or keep it blocked for a commit-ordered backend feed.
No choice is assumed. The stronger feed would need runtime ownership and a
publication/recovery contract; it is not a UI polling change.

Local evidence: `chevo-web-monitor-cursor-contract/results.json`, outside Git.
Database identity and UTF8 were checked before creating the random owned schema;
both writer connections were settled and the schema dropped in `finally`.
No poller, API, migration, repository test or runtime producer changed. No
provider, worker, browser, game, production deployment or merge occurred.

## Destructive actions

The page advertises Latest 5/10/20/50/100. Its GET handler permits all five,
but `chimDeleteLatestVisibleEventLogRows` refuses 5 and 10 before any database
call. For 20/50/100 it selects visible IDs with the same clock order and then
issues a separate deletion; the helper does not provide an atomic selection/
delete snapshot or recovery contract. A native port must not reproduce a
successful-delete message for a refused donor action.

Bulk selection separately checks submitted positive IDs. Reset deletes the
whole legacy event table, including display-hidden rows. Single-row helper
deletion checks fixed visibility, reports an already-missing row as zero and
reports a delete failure. These are different scopes, not one interchangeable
Delete operation. None is executed against a real database by this audit.
Native events remain read-only pending event-owner reconciliation, active work,
shared-recipient, guard and recovery rules; the earlier mutation-plan question
remains separate from the display-preference question.

## Evidence and remaining gates

Controller artifacts: `artifacts/chevo-web-event-filter-contract/` outside Git.
Five source blobs are pinned/fingerprinted: the page, API, event helper, shared
table helper and separate table initializer. The exact API query region was
extracted without loading configuration or the server.

41 assertions run the pinned helper and extracted query region under PHP without
its database extension. A fake adapter records every read/upsert/delete/query;
there is no real database connection. Checks cover fixed exclusions, saved-list
normalization/read/write scope, escaping, exact and list predicate differences,
page/incremental/game-time query branches, Latest 5/10 refusal, valid latest
selection/deletion shape and single-row invalid/missing/failure outcomes.
They establish source behavior with synthetic results, not concurrent-query,
live-browser, deletion, recovery or monitoring acceptance.

The authorized fallback was used while the UI worker was quota-limited.
No product code, repository tests/dependencies, provider, runtime settings,
worker, production deployment, merge or game/rig test changes. Independent
review, real-browser acceptance and target integration remain unverified.

Base: draft #204, `dae09049fbf93addc6f415cd773702c43ded73e2`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.

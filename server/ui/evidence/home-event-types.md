# Home recorded event-type breakdown

The pinned donor Home groups every `eventlog` row by `type`, ordered by count,
and opens a Total Events dialog. CHIM 4 stores the corresponding recorded type
in `core_context_event.event_type`, indexed with `playthrough_id`. The adapter
groups the complete selected timeline in SQL before paging; it does not group
one Event Log page or infer donor gameplay categories.

## API validation

- PostgreSQL: 35 checks with 511 events, 505 types and 11 pages. Every group
  matched an independent SQL projection, including tied counts, repeated types,
  literal markup, foreign-scope exclusion and totals beyond 500 rows.
- Invalid/missing/unknown scopes, bounded options, retained caller transactions
  and unchanged temporary/shared event rows were checked. The owned test schema
  was dropped afterwards.
- In-memory SQLite: scoped totals and both one-row pages passed; the read
  transaction closed normally.
- HTTP: 14 checks across root, `/chevo` and nested mounts, matching native event
  totals, no-store responses, invalid options, unknown paths/scopes and refused
  POST/PATCH/DELETE. PHP lint passed for all four changed PHP files.

External evidence: `artifacts/chevo-web-home-event-types` in the controller's
CHIM workspace. The 505-group fixture completed paging and validation in about
11 ms locally; this is not a production-scale benchmark. The existing scoped
type index serves this read; no migration, event writer or runtime owner changes.

## Home dialog

Home's Event Types action is enabled only after resolving one valid active
playthrough. Opening the dialog reads the first 50 groups; there is no eager
group read. Previous/Next page the complete group set, and Refresh restarts at
the first page. Nonempty types link to the scoped exact-type Event Log filter.
An empty stored type is labeled without an unfiltered link.

The dialog checks scope, page completeness, count shape, duplicate types and
available sum invariants before replacing rows. Failed reads retain verified
rows. Closing, scope changes and page disposal abort/retire requests; late
responses cannot repaint a new scope. Removed last pages reposition once.
Type text and links are escaped. It uses the existing catalog dialog styles.

Thirteen full-rendered-Home DOM scenarios passed with all three Home modules,
including a live nested read against the isolated native API. Nine UI HTTP
checks verified root/nested mounts, exact served scripts and dependency order.
The prior 14 location and 15 detected-mod DOM scenarios also passed. PHP lint,
JavaScript syntax and diff checks passed. External UI evidence is in
`artifacts/chevo-web-home-event-type-ui` in the controller's CHIM workspace.
DOM dialog/focus behavior is simulated and does not prove browser acceptance.

## Remaining gates

No real-browser, concurrent-writer, independent-review, game or
production-deployment claim is made. Browser control
remains blocked by the previously reported Windows URL-policy enforcement gate.

# Roleplay Events evidence and action map

Roleplay now has the donor's three groups and ten destinations from
`HerikaServer/ui/tmpl/events_memories_navigation.php` at
`748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`. Events remains the default.
This was the initial Events slice. Later destination slices are tracked in
`../PORTING.md`; this evidence does not certify their current implementation.
No destination is replaced by NPC lists, generic health data or fabricated counters.

Events selects the active playthrough or the explicit playthrough query value.
With no active playthrough it requires a saved-playthrough choice and performs
no event query. List and detail requests include `filter[playthrough_id]`.
Detail uses the list API with both ID and playthrough filters, so it does not
first fetch a record from a different timeline and hide it afterwards. Explicit
scope is preserved in Roleplay navigation. Unknown/malformed scopes are refused.

The table maps Event to event_type/dialogue_status, Events to a JSON payload
preview, People Present to stable participants with current NPC names, Tamrielic
Time to WorldManager::clock(gamets), Time (UTC) to recorded_at, and Location to
the current catalog label. Labels are not historical snapshots. View shows the
full stored record and payload. Payload previews stop at 400 characters.
The edit API's additive read-only `_display` projection supplies those labels
and canonical clock, using at most two batch label queries per returned page.
No event, NPC, location, memory or gameplay data is changed by this projection.

| Donor Events action | Current mapping and remaining work |
| --- | --- |
| Event Log table, people, game/server times | Dedicated scoped read adapter; current-name provenance is explicit. |
| Pagination and refresh | Native 50-row pages, bounded donor numbered navigation and manual refresh; stale offsets correct once. Opt-in `event_order=log` sorts descending by native gamets, gametm, recorded_at and ID. Native clocks remain distinct from donor ts/localts; see `event-log-order.md` and `event-log-pages.md`. |
| Search (native convenience) | Existing text-column search and exact event-type filter. The pinned Event Log page/table helper does not establish a free-text/payload search action; do not treat an invented full-payload search requirement as donor parity. Current search remains explicitly text-only. See `event-log-filter-contract.md`. |
| View full record | Fresh scoped read; escaped table data and textContent detail JSON; invalid IDs and superseded reads are rejected. |
| Live monitoring | Not ported. Donor five-second polling uses an ID window followed by clock ordering, not repeated first-page refresh. Real isolated transactions prove that ID watermarks can miss late commits; best-effort versus commit-ordered feed choice is pending. See `event-log-filter-contract.md`. |
| Persisted hide/show event types | Not ported. Donor saves one server-wide display list plus fixed exclusions; preference scope choice is pending and must not change AI-context filtering. See `event-log-filter-contract.md`. |
| Delete Selected; Delete Latest 5/10/20/50/100; Delete All | Not ported. The donor page advertises 5/10 but its helper refuses both; 20/50/100 select visible IDs then delete separately. Native reconciliation/recovery is still required; see `event-log-filter-contract.md`. |

## Validation

Existing edit tests passed: 19 tests, 378 assertions. JavaScript/PHP syntax
and whitespace passed. An initial scratch runtime disappeared; its handles
and both listeners were confirmed missing before a fresh isolated runtime was
created. All migrations applied there and the final API/renderer/HTTP probes
were rerun against freshly seeded disposable records.

Real API checks used 51 active-playthrough events, one separate inactive event,
one NPC and one location. They covered current labels, canonical day-zero clock,
read-only schema description, scoped list/detail isolation, refusal to filter a
computed field, DELETE refusal (405) and unchanged event rows after inspection.
Exact-source renderer/detail VM checks covered active default, explicit inactive
scope, no-active/invalid-scope no-read behavior, escaped labels/payloads, paging,
clock display, wrong-timeline detail, late reads, empty and failed reads. Forty-five
HTTP page/asset checks covered all ten tabs, three groups, default Events,
explicit scope links, exact assets, and preservation of Configuration/Control
at root and two nested prefixes. Legacy-link VM checks passed. No new test files
were committed, no providers were called and no production/game state changed.

The VM uses element doubles and is not a DOM or browser test. Browser comparison
at 1440/768/390, focus/Escape, keyboard, Back/reload and actual navigation remain
unverified. This is a partial Events port, not acceptance of the missing actions,
the other Roleplay pages or the full web port. No merge or deployment occurred.

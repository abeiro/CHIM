# Home action map and browser evidence

Reference: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/home.php`. The Home route now has its own template and script instead of
opening the NPC editor. This is a partial adapter, not full Home acceptance.

| Donor surface / action | Current delivery and remaining contract |
| --- | --- |
| Home entry, shared menu, seven widgets, responsive grid | Dedicated Home at `/ui/` and `?section=home`. Existing entity hashes redirect to the existing editor. Seven `.home-widget` sections, including a server-wide LLM Completion card. The grid follows the donor card style in an explicit three/two/one-column layout rather than the donor auto-fit 300px pattern; see "Home restyle" below. Exact visual parity remains open. |
| Playthrough Management, CHIM Wiki, AI/LLM Tier List | Original three links restored. Management points to the port's explicit storage gap. External destinations preserved, not opened during testing. |
| Current Playthrough: player name, last played, game clock, CHIM mode, model, compact chat, background NPC count/processor, current quests | Current active UUID, latest recorded event clock and activity time, conversation mode and history format read through existing APIs. Activity time is labelled recorded activity, not last gameplay or liveness. History format is not labelled donor Compact Chat. Player name, CHIM mode, simulation/processor status and quests still require current-state projections. No worker is started by a Home GET. |
| Recent Dialogue: newest five lines, UTC and Tamrielic time | Merge at most five rows each of `dialogue`, `ambient_dialogue`, `menu_dialogue`; newest five by recorded UTC, stable ascending ID ties. All reads filter the active playthrough. Recorded speaker/text and delivery state are shown. Includes pending lines without claiming they were spoken. Clock uses the existing server projection. |
| CHIM Stats: event count/breakdown dialog, Oghma, summaries, diaries, deaths, items, books, player messages | Exact active-playthrough event and book-read-event totals use list totals, never one page length. The event-type breakdown now has complete grouped counts and a bounded dialog; see `home-event-types.md`. Readings are not distinct books. Other counters need explicit storage/taxonomy mappings; generic memory records are not summary/diary counts. |
| CHIM Stats: LLM success card cycles 24h, 72h, 1w, lifetime | Implemented using native recorded completion outcomes, with all four periods, explicit server-wide scope, all-status denominator, unknown bucket and manual Refresh. No gameplay-success claim, token estimate or monetary total; see `home-request-outcomes.md`. Browser acceptance pending. |
| CHIM Stats: locations dialog; detected mods dialog | Both now have bounded read projections and dialogs. Locations includes shared game/curated records and selected-playthrough player records with stable identities. Detected Mods excludes retained empty-prefix rows. Browser acceptance remains pending. Neither dialog authorizes teleporting or changing load order. |
| Latest Diary Entry: latest author/topic/content, date; generate/play/pause audio | Missing diary storage and audio-generation/playback contract. Read-only memory records cannot substitute. |
| Recent Most Used Words: newest 10,000 chat lines, speaker/context stripping, stop-word filtering, cloud layout/resize | Complete native dialogue sample, donor-rule aggregate and native SVG cloud implemented. Frequency sizing, pointer/focus/keyboard counts, local resize and full count table require no external scripts. Browser acceptance pending. Speakers are separate fields; no mass browser download or silently smaller sample. See `home-dialogue-words.md`. |
| Recent Relationship Changes: five changes, labels/context, timeline link | Authored current relationship state exists, but no verified recorded change-history projection. Current state cannot fabricate past changes. |
| Skyrim Stats: grouped observed game counters | Needs a saved current-state projection of actual game observations and category/key mapping. Missing counters do not render as zero. |
| Header server/plugin version and social links; decorative footer link | Shared shell currently retains its existing header. Donor version/plugin-presence and ancillary link parity remain open. No stale donor release number is displayed as current. |

## Verification

- Real isolated migrated database, supported in-app browser, source served from
  the isolated runtime. No deployment, provider requests or worker changes.
- At 1280 and 390px the route rendered its own Home content. At 390px all seven
  sections were present, the grid stacked to one column and document width
  remained 390px. Screenshots: `D:/build/chevo-web-home/browser/`.
- Seven disposable active dialogue rows across the three types and a newer
  inactive dialogue row tested merge ordering and scope. The UI showed active
  rows 7 through 3, never the inactive line. Markup in text displayed literally;
  no script element appeared. Pending versus spoken was visible.
- Active event total was 58, including the seven fixtures; book-read events
  remained zero. The Event Log link carried the exact active UUID.
- No-active state displayed no timeline data. The active flag was restored.
- `/ui/#entity/npc/1` redirected to the existing NPC editor and opened its detail.
- Root, `/chevo` and `/review/nested` Home GETs plus both assets returned 200.
  Browser error logs were empty. PHP lint, JavaScript syntax and diff checks passed.

The page makes nine bounded reads with an active timeline: one active-playthrough
read, seven event-list reads and one finite configuration read. Event list totals
can scan the selected timeline; no scale benchmark or aggregate-query optimization
is claimed. Browser response-failure and active-switch races remain untested.

## Recorded-time precision correction

The API's PreciseDateTimeType normalizes recorded timestamps to UTC, and the
edit serializer emits six fractional digits. Parsing those timestamps through
JavaScript dates discarded sub-millisecond differences when merging dialogue
types. Six real fixture lines one microsecond apart reproduced the defect:
the browser showed lines 1 through 5, omitting newest line 6.

Compare the canonical timestamp strings directly before the existing BigInt ID
tie-break. The same browser fixture then showed lines 6 through 2, correctly
descending. No extra reads, backend changes or layout changes. Browser error
logs were empty; syntax and diff checks passed. An exact-comparator probe also
passed equal timestamps with IDs beyond the safe Number range. A fresh API
sample retained the required UTC/six-digit format. Screenshots:
`D:/build/chevo-web-home-precision/browser/before.jpg` and `after.jpg`.

## Detected Mods follow-up

Home CHIM Stats now reads a count of plugins with nonempty recorded prefixes
and opens a paged Detected Mods dialog. The mapping is the pinned donor's
`game_plugins` count/table: Load Order, Plugin, FormID Prefix and Full/Light.
CHIM 4 retains missing plugins instead of deleting their identities, so the new
read projection explicitly excludes their empty-prefix rows and reports that
retained count separately. This is the server's latest recorded manifest, not
playthrough-scoped state or evidence that the game is currently running.

`LoadOrderRead` validates GET status/page options; the configured
`LoadOrderReadDAO` reads counts and one bounded page in a read-only
repeatable PostgreSQL transaction, or a SQLite read transaction. Default pages
contain 50 rows, with a 200-row API maximum. Full rows precede light rows, ordered
by native indices and canonical name. Every page is a fresh snapshot. No native
manifest writer, identity model, generic plugin CRUD or game protocol changes.

The Home count read is independent of active-timeline widgets. No catalog page
is fetched before opening the dialog. Previous/Next and first-page Refresh keep
reads bounded; stale last pages reposition once. Invalid fields/counts/scope or
prefix/index mismatches refuse the new page rather than showing a partial table.
Errors keep previous results. Close/Escape aborts and retires late reads, restores
the opener, and allows reopening; page disposal retires the viewer. Count failures
can recover through opening the viewer. Names/prefixes render literally.

External evidence: `chevo-web-home-detected-mods/` in controller CHIM artifacts.

- 37 PostgreSQL/SQLite checks cover empty stores, native manifest synchronization,
  502 loaded plus two retained plugins, all 11 pages compared to exact SQL order,
  full zero/light boundary prefixes and booleans, rejected bounds/query types,
  caller-transaction protection and closed read transactions. Every plugin field
  and the shared isolated-browser fixture remain unchanged by reads. PostgreSQL
  fixtures use a dropped owned schema; SQLite is in-memory. Page/validation reads
  took about 7 ms in this fixture, not a production capacity benchmark. Actual
  concurrent-writer acceptance was not run.
- 15 full rendered-Home DOM scenarios cover count-only initial loading, no-active-
  timeline access, full/light fields and literal names, 50/3 paging/refresh,
  close/cancel/disposal, late count/page replies, empty/error/inconsistent pages,
  existing seven widgets/scoped events, actual PostgreSQL serialization and live
  nested read APIs. No provider or mutation request is made. Dialog/focus behavior
  is simulated, not browser proof.
- 26 root/nested HTTP route/asset/schema and refusal checks pass. POST/PATCH/DELETE
  are refused; the existing generic plugin read remains unchanged. Changed PHP
  lint, JavaScript syntax and diff checks pass. No test files/dependencies added.

No production deployment, merge, native/game liveness or independent Claude
review claimed. Claude quota remains unavailable; the authorized Codex fallback
was used. Browser visual/width/keyboard acceptance remains blocked by the Windows
URL-policy gate. Locations and the other missing Home widgets remain separate.

## Recorded Locations follow-up

The donor Home available-location table shows names and FormIDs, without a
teleport action. CHIM 4 identifies game locations by plugin/local FormID and
curated/player places by a stable catalog ID. Home now exposes that native
identity model without treating `last_seen_rid` as a current travel destination.
The location exporter, resolver, computed map/marker state and registration are
unchanged.

`LocationCatalogRead` validates optional canonical playthrough scope and bounded
page options; its configured DAO filters ownership in SQL before count/list
reads. Shared scope includes game/curated rows with null owner. Selected scope
adds only that existing playthrough's player rows; foreign, orphaned player and
inconsistently owned shared-kind rows are excluded. Unknown playthroughs return
404 instead of a shared fallback. String IDs retain signed-64-bit precision.
Name/ID ordering preserves distinct locations with duplicate names. PostgreSQL
uses a read-only repeatable snapshot; SQLite is supported. Each page is fresh,
not an immutable cross-page export.

Home chooses scope from its existing active-playthrough read. With no active
playthrough it explicitly shows shared-only locations; ambiguous/invalid scope
leaves the viewer unavailable. Only a count loads initially. Opening loads 50
rows; Previous/Next and first-page Refresh stay bounded. Scope changes close and
retire the old viewer before new private names can render. Ownership/identity/
count mismatches reject the whole new page. Close/Escape, errors, late responses
and disposal preserve read-only behavior. Dialog styles are shared with Detected
Mods; that viewer retains its separate lifecycle and server-wide semantics.

External evidence: `chevo-web-home-location-catalog/` in controller CHIM artifacts.

- 43 named PostgreSQL/SQLite checks plus row-by-row ownership checks for 505
  visible records cover 503 shared and two owned locations across 11 pages,
  foreign/orphan/inconsistent ownership exclusions, duplicate-name ordering,
  exact bigint IDs, unknown scopes, invalid options and transaction boundaries.
  Changing a runtime trace does not alter the identity projection. Every location
  field is restored/unchanged after probes; the shared browser fixture remains
  untouched. Owned schema cleanup and in-memory SQLite keep tests isolated.
  Page/validation reads took about 13 ms in this fixture, not a capacity benchmark.
- 14 rendered-Home DOM scenarios cover shared/selected scope, no eager pages,
  50/2 and 50/3 navigation, stable IDs and literal names, exact bigint display,
  foreign-row rejection, scope changes with late replies, count/page errors,
  duplicate locks, cancel/reopen/disposal, ambiguous scope, empty catalogs,
  PostgreSQL serialization and live nested reads. No provider, game or authoring
  request is made; dialog/focus behavior is simulated, not browser proof.
- 34 HTTP root/nested route/asset/schema/refusal checks pass, including script
  order, unknown UUIDs, malformed query arrays and refused POST/PATCH/DELETE.
  Existing generic location reads remain unchanged. The prior Detected Mods
  15 DOM scenarios and 26 HTTP checks also pass against shared styling/hooks.
- Changed PHP lint, JavaScript syntax and diff checks pass. No new test files,
  dependencies, schema changes, location writes, workers or game RPCs committed.

Real-browser visual/width/keyboard and concurrent-writer acceptance remain
unverified. Claude quota is unavailable; the authorized Codex fallback was used
without an independent-review claim. No deployment, merge or native travel proof.

## Home restyle

Presentation-only pass over `home.twig`, `home.css` and `home.js` against the
pinned donor `ui/home.php`. Endpoints, queries, scope checks, validation,
sequencing, dialog markup and helper scripts stay as they were. Static checks:
`node --check ui/assets/home.js` and `git diff --check`; the controller runs
browser and DOM-scenario validation separately.

- Layout: three columns at 1100px and wider (Current Playthrough, Recent
  Dialogue, CHIM Stats), two from 821 to 1099px with CHIM Stats full width,
  one at 820px and below in source order. Recorded Server and LLM Completion
  pair as a quieter row in the wider layouts. LLM Completion is its own
  `[data-home-request-outcomes]` card and `data-home-words` sits on its
  `section`; the word cloud and unavailable panel span the full width.
- Recorded versus live: the Current Playthrough activity field is explicitly
  recorded ("Last recorded activity (UTC)"), and the liveness caveat is
  consolidated in the page note, "Server and game status require a live
  check." Recorded Server and LLM Completion carry a "Server-wide" label.
- States: every `role="status"` line stays visible outside the disclosures,
  and Home-owned failures set `data-state="error"`, shown boxed. The LLM
  Completion figure stays hidden until a read succeeds and the period hint
  shows while the cycle button is enabled, so status and Refresh carry a
  failed first read. At 600px and below, card buttons and the heading,
  shortcut and Event Log links are at least 44px tall.

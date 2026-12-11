# Roleplay Memories: scoped inspection

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/events-memories.php` Memory Summaries tab. The native target is `core_memory`:
long-term text from context windows or copied sources, with playthrough,
owner/participants, source provenance, game clocks and creation time. This is
not a donor `memory_summary` table or a reconstructed packed-memory envelope.

## New read API

GET `/api/v1/edit/playthrough/{uuid}/memories` requires the canonical lowercase
playthrough UUID. Options are `limit` (1–200; default 50), `offset` (0–1,000,000),
`owner` (`all`, `public`, or a positive character ID), `character` (positive
participant ID), literal text/tag `q`, and exact `source`. Text filters are
UTF-8, at most 128 characters and contain no NUL. Unknown options are refused.

`owner=all` includes private records under the existing local administration
boundary; it is not a claim that every NPC can retrieve them. `public` means
owner is NULL. A numeric owner selects only that private owner. Participant
membership is independent and combines with the owner filter. Retrieval access
rules and runtime workers are not called or changed.

The list returns exact total, scope and bounded previews, ordered by descending
`gamets`, `gametm`, then memory ID. Full text and participant JSON are not fetched
for list rows. IDs and bigint clocks/provenance use decimal strings, avoiding
browser number rounding. Owner/location labels are current catalog labels,
limited to 200 characters; they are not historical snapshots. Game display uses
WorldManager's existing clock. Invalid participant metadata has unknown (null)
count, rather than an invented zero.

GET the same path plus `/{memory_id}` reads full text/tags, source provenance and
stored participant JSON. Owner/participant/search/source filters remain in SQL
before selecting full fields. List paging options are refused on detail. Wrong
scope or filters cannot return the row. Full detail refuses more than 1 MiB of
stored text/tags/source/participant bytes, with no partial result. Participant
JSON is a string so the inspection never rounds or repairs stored IDs.

Both paths are GET-only, `no-store`, and read one database snapshot. SQL reads
use Database's configured connection. MemoryDAO, memory workers, retrieval,
embedding/search columns, schema and save/load behavior remain unchanged. The
new DAO is registered alongside existing readers. Counts/search may scan the
selected timeline on an explicit admin request; previews and response pages are
bounded, with owner/location labels joined in the same query.

## Donor actions and remaining contracts

| Action | Current boundary |
| --- | --- |
| List summaries, time, companions/tags | Dedicated scoped table with owner/participant/source/text filters and paging. Participant IDs/count are stored; labels are current. |
| View full memory | Dedicated scoped full text/provenance dialog. No packed-message/classifier data is fabricated. |
| Embedding/native-vector status | Not in this read projection. Configuration flags cannot prove a row has a current embedding. |
| Edit summary | Generic memory CRUD exists, but its text edit does not invalidate a stored embedding or provide this adapter's revision/recovery contract. Do not wire the donor edit to it. |
| Delete row / Delete all | Generic removal is not a reviewed recovery/cursor/source contract. Requires explicit memory-owner decisions before adding this port's controls. |
| Sync memories | Would invoke existing memory-source/context/embedding work. No bounded UI job/progress/cost contract is added; workers are preserved. |
| Configure memory | Existing Global Settings memory controls remain the owner; no settings or service status is invented here. |

## Validation

48 isolated PostgreSQL checks passed for scope, exact public/private owner and
participant filters, source/text/tag search, literal wildcard characters and
Unicode case search, exact descending ties, pagination, malformed input, large
IDs, labels, microsecond UTC time, full literal text and provenance. Existing
memory rows including generated search/embedding state were unchanged by reads.
Large text is truncated in SQL for list previews; an oversized private detail
was refused without partial return, and remained inaccessible through public or
another timeline's detail filters. Malformed participant metadata stayed intact.

SQLite scoped preview/detail, participant filtering and bigint precision passed.
29 HTTP checks passed, including nested paths, methods, input and cross-scope/
owner refusals. Three explicit read fixtures were added to the isolated UTF-8
database only; no worker or provider was invoked. Existing edit/memory/save-state
suite passed 60 tests and 564 assertions. Changed PHP lint and diff checks passed.
No new product tests, migration or dependency.

At the API prerequisite head, UI and browser acceptance were pending. No production deployment, Edit/Delete/
Sync action, real-game test or claim of completed Memories parity. Read snapshots
are enforced by the transaction; concurrent-worker fault injection was not run.

## Dedicated Memories page

The Memories tab now loads a dedicated read page. It selects the active timeline
or an explicit saved playthrough; missing, unknown and ambiguous active state
require a deliberate choice and perform no memory query. Invalid URL filters
are refused before data reads, with a Reset memory filters link.

The form supports all/public/one-private-owner, participant ID, literal text/tag
search and exact source type. Search resets paging. Fifty-row page/refresh links
retain the exact scope and filters. The table labels private owners, current
owner/location names, stored participant count, source, episode, both game/server
time and a short text/tag preview. Native bigint IDs remain strings throughout.
The full-text dialog reuses all filters and checks the returned scope, owner and
ID before displaying anything. Text, tags and stored participant JSON render
literally; source/provenance fields remain inspectable. Close/Escape aborts reads
and retires late results. Page disposal prevents further reads.

This is administrative inspection, not NPC retrieval or embedding-status proof.
The page links to existing memory settings. Edit, Delete and Sync remain visibly
unavailable under their unresolved native reconciliation/recovery/job contracts.
No memory mutation or worker trigger is added to the UI.

Eleven full-source DOM simulations using live read APIs and boundary/delay
responses passed: active/inactive scopes; private owner/participant/text/source
filters; missing/ambiguous/unknown scopes without fallback; invalid URLs;
filter-preserving pagination; exact bigint detail; literal text; owner mismatch
refusals; empty results; cancellation/disposal. Twelve HTTP template/asset checks
passed across root, /chevo and nested prefixes and retained Events/Responses/Books
script selection and scoped navigation. The 29 backend read/refusal checks,
JavaScript syntax, PHP lint and diff checks passed. No new product test dependency.

Real browser testing was attempted through the bundled computer-use skill's
supported entry point. Window-state capture stopped with:
“Computer Use has been stopped for this turn because browser URL policy
enforcement is not yet supported for the current Windows browser.” No browser
input followed, and no alternate automation was used. Real layout, keyboard,
focus, Back/reload and filter/detail browser acceptance remain unverified.
No screenshot, production deployment, provider/worker call, merge or native-game
verification is claimed. Claude remained quota-limited; used the authorized
Codex fallback.

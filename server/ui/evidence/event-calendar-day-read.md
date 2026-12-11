# Adventure calendar day records

Component: scoped backend read, following the month-count contract in
`event-calendar-read.md`. Calendar UI, participant/location presentation,
complete downloads and donor-only event producers remain unfinished.

`GET /api/v1/edit/event-calendar/day` requires an existing explicit canonical
playthrough UUID. UTC uses `clock=utc&date=YYYY-MM-DD`, valid Gregorian dates in
years 0001–9998. Game time uses `clock=game&day=0` or another canonical
nonnegative day within the month reader's integer bound. There is no active-scope
fallback. Extra paths/options are refused. Responses use `Cache-Control: no-store`.

`limit` defaults to 50 (1–100); `offset` defaults to 0 (0–1000000).
The response includes exact `total_events`, `items`, paging and clock boundaries.
Selection exactly matches month counts: known native event types except memory
recall, with null or spoken dialogue status. UTC ordering is recorded time then
ID; game ordering is game timestamp, game tick then ID. Numeric IDs and game
times are strings to preserve precision. Recorded timestamps retain the database
offset representation. Pages across separate requests are not a frozen export.

Each item returns event type, times and the stored narrative `payload.text` only
when it is a JSON string. Preview text is capped at 4000 Unicode characters;
`text_length` and `text_truncated` make shortening explicit. Text is raw data and
must be rendered as text by a future UI. No narrative is regenerated, no other
payload or context metadata is returned, and no event is changed. No participant
or location labels are claimed by this component.

Scope existence, count and rows share the existing own read-only snapshot.
SQL counts the whole day and returns only a bounded page. No producer, worker,
schema, runtime index or dependency changes. UTC range reads can scan a scope;
fixture timings do not establish production capacity.

Validation on the isolated branch, 2026-11-14:

- 2109 PostgreSQL/SQLite checks, including the prior 55 month checks, 1001-row
  day paging without duplicate IDs, UTC boundaries/leap days, excluded status,
  type and foreign scope, strict dates/paging, Unicode truncation, nonstring
  narrative refusal, private payload exclusion and unchanged event fields.
- PostgreSQL fixture used Pacific/Auckland session time; owned schema dropped.
  Shared PostgreSQL events remained unchanged. SQLite memory database closed.
- 27 real isolated HTTP checks across root and two mount prefixes: day response,
  no-store, required scope, invalid options, missing scope, paths and methods.
- Changed PHP files linted; existing EntityEditor suite run separately.

Scratch evidence: `artifacts/chevo-web-event-calendar-day-read/` outside Git.
No browser, independent review, gameplay or production deployment proof.
Base is the preceding calendar draft, not latest unstable; target integration
remains unverified. Current fetched target is still
`3a810f24c20d745774271be85e75f4a095bc5e44`.

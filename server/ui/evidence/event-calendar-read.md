# Event-calendar month-count prerequisite

GET `/api/v1/edit/event-calendar` counts existing happened observations in one
explicitly selected playthrough. It returns every day of one month, including
empty days. Calendar UI, day records, narrated grouping, export, Diaries and
full donor event-type parity remain separate unfinished work.

Supply canonical lowercase playthrough UUID and exactly one clock/window:

- clock=utc with month=YYYY-MM, years 0001–9998. Uses recorded_at in UTC,
  independent of PostgreSQL session time zone, with Gregorian leap years.
- clock=game with canonical nonnegative integer day since the native epoch.
  Uses WorldManager's existing date labels to derive month boundaries without
  copying its month table. The integer bound reserves a complete month before
  overflow. Native game years have no leap day.

Responses include playthrough_id, selection=happened_observations, clock,
month, from/before bounds, event_types, total_events and at most 31 days.
Game days also have game_day. Dates before game day zero in the epoch month
have available=false/events=null, not fabricated empty history. Other days
carry exact counts, including zero.

Included types are the native ContextEventType cases except memory.recall.
Spoken dialogue and NULL-status observations count; pending/cancelled dialogue
and unknown legacy types do not. This is not the donor's 15-type narrative
selection, a next-prompt trace or proof of heard speech.

## Consistency and cost

The read owns a transaction: PostgreSQL repeatable-read/read-only or a SQLite
snapshot. Caller transactions are refused. Unknown scope is 404 with no active/
default fallback or creation. Extra keys/paths and non-GET methods refuse;
responses are no-store and unexpected errors log a fixed marker/class only.

Scope existence plus SQL month grouping returns no payload, participant list,
private text or per-event IDs. Game windows can use the existing timeline/game
time index; UTC counts may scan that scope. No new index/capacity claim. At
most 31 groups enter application memory, with no per-day requests, polling,
migration, producer/worker or provider changes.

## Evidence and remaining work

Controller artifacts: `artifacts/chevo-web-event-calendar-read` in CHIM.

- 55 PostgreSQL/SQLite checks use 1010 selected-timeline records and one foreign
  record: complete beyond-page counts, microsecond UTC boundaries under a
  non-UTC PostgreSQL session, game month/year boundaries, UTC leap versus
  native non-leap February, unavailable pre-epoch days, status/type/scope
  exclusions, malformed/overflow options, unknown scope and caller-transaction
  preservation. All temporary/shared event fields remain unchanged; the owned
  schema is dropped and SQLite memory database closed.
- Local PostgreSQL count/month timings were about 0.25/1.04 ms, SQLite about
  0.05/0.45 ms. These are approximate fixture measurements, not capacity tests.
- 27 real root/nested HTTP checks cover both clocks, refusal paths and no-store.
- Existing EntityEditor suite: 19 tests, 378 assertions. Four changed PHP files
  lint and diff checks pass. No repository test/dependency was added.

Tested source is the original draft stack; updated unstable
3a810f24c20d745774271be85e75f4a095bc5e44 remains unintegrated. Independent
review, calendar/date/export UI and browser acceptance remain open. The Diaries
decision is unchanged. No production deployment, merge, donor replay, provider
or native-game acceptance.

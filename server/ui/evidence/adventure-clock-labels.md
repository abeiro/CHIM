# Readable Adventure event clocks

Adventure day records previously showed only raw game ticks and recorded offset
timestamps. They now show the existing native game date/time/period and UTC with
all six fractional digits, retaining the original values under Raw event times.
The browser displays server labels directly; it does not treat native game ticks
as Unix time or round microseconds through a browser date object.

The calendar DAO derives `game_clock` from the existing WorldManager clock and
`recorded_at_utc` from valid stored offset timestamps. The CSV consumes these same
fields, replacing its separate conversion. No new query, producer, clock model,
database field, dependency or configuration is added. Month counts, scope,
selection, event order and export size guards remain unchanged.

Negative legacy game times retain exact raw ticks with a null derived game clock.
Unreadable or normalization-warning audit timestamps retain raw text with null
UTC. The day view states that those values are unavailable; CSV continues to
refuse a complete export with an unreadable audit timestamp. No current time,
normalized calendar day or invented game date is substituted for bad data.

Validation on the isolated branch:

- 2462 PostgreSQL/SQLite assertions, including the complete preceding calendar,
  people/location and export probes. New checks cover native epoch, last/first
  month minute and year transitions; positive/negative offsets and UTC Z values;
  microsecond preservation under PostgreSQL Pacific/Auckland session time; raw
  representation retention; malformed legacy dates/times, negative game ticks
  and exact maximum signed game time. Owned fixture edits were restored, reads
  changed no stored values, and owned schemas were removed.
- The preceding complete-export boundary, concurrent snapshot, escaping and
  stream-failure checks continue to pass under an explicit 128 MiB PHP limit.
  Fixture peaks are not production capacity or operating-system memory proof.
- 74 real owned HTTP checks include nonempty JSON day records and field-by-field
  agreement with CSV clock labels at three mount prefixes, plus the preceding
  attachment/error/immutability checks. Child server stops and owned schema is
  dropped; shared event/catalog rows stay unchanged.
- 33 simulated DOM groups include readable labels, exact UTC text and semantic
  time attribute, inspectable raw values, escaped labels, unavailable legacy
  clocks and malformed derived-clock refusals. No extra client reads are made.
  Another 15 HTTP/composed DOM groups verify actual PHP/Twig/assets with both
  clocks at three mounts. Both changed PHP files lint, JavaScript syntax and
  complete diff checks pass. No repository test files were added.

Scratch probes/results: `artifacts/chevo-web-adventure-clock-labels/` outside Git.
The implementation used the existing user-authorized fallback while the UI
worker was quota-limited. Real browser layout/keyboard/download acceptance and
independent review remain open; simulated DOM and HTTP do not replace them.
No production deployment, merge, provider call or game/rig test occurred.

Base: exports draft #199, `ae6f6119e3588fcba7e7ce1941301bfde49ed357`.
Latest fetched unstable remains `3a810f24c20d745774271be85e75f4a095bc5e44`;
target integration and missing donor producer parity remain unverified.

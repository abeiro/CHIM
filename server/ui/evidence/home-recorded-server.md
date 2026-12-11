# Home recorded server information

Home previously left native server version/status unbound because running
`ServerStatus` performs checks and can save a status record. The native
`Server::saveStatusCheck()` documents the lowest-ID server row as this
installation's record. A saved record can be inspected without invoking that
writer or its live checks.

`GET /edit/server/recorded-status` now reads one allowlisted summary using that
same lowest-ID rule. One bounded SQL statement selects id, version, release
name/date, a recognized status and check timestamp. It does not select the
diagnostic report, schema-version detail or timezone-free last-client time.
No status checker, migration runner, producer, provider or save method is called.
The existing generic server entity remains read-only and otherwise unchanged.

The response uses `scope:installation_record`. No row means
`available:false, server:null`, not a newly created row or a fabricated version.
Known stored statuses are `ok` and `pending`; other/null values are unavailable.
Version/name retain the native 255-character bounds. Invalid legacy lengths
refuse the read with a static error; unreadable/missing dates stay null.
Timezone-bearing audit times convert to UTC with all six microsecond digits.
A timezone-free legacy timestamp is not assigned a guessed timezone. Errors
outside normal refusals use a fixed log marker/exception class and generic
response. Only GET, the exact path and no query parameters are accepted;
responses use no-store.

The Recorded Server widget reads this summary once and on explicit Refresh
saved record. It presents literal release fields, recorded result and check
time, with an explicit saved-data/liveness distinction. A read failure retains
the prior verified record and allows retry. Malformed replies do not replace
it. Pending reads disable duplicate refresh; page disposal aborts/ignores late
responses. Server identity is independent of the active playthrough, so a
timeline-resolution failure cannot erase its record.

The native status writer can initialize version with a schema identifier and
release name `local`. The displayed field is therefore recorded information,
not proof of the currently executing build or an original donor release label.
Current service/game liveness and client/plugin version reporting remain
separate incomplete requirements; no successful status is inferred from an
old row, timestamp, nonempty release string or a loaded page.

## Verification

Controller artifacts: `artifacts/chevo-web-home-recorded-server/` outside Git.

- 38 PostgreSQL/SQLite assertions cover empty no-create reads, lowest-ID
  selection versus newer other records, exact response keys, large private
  diagnostic exclusion, complete-row preservation, known/unknown statuses,
  null/invalid dates, zone-free refusal, offsets/fractions, non-UTC session/PHP
  timezone, Unicode limits and overlong legacy text refusal. Owned PostgreSQL
  schema is dropped; SQLite memory is closed; shared server records are unchanged.
- 25 owned HTTP assertions cover empty/no-create and saved reads at root/two
  nested prefixes, no-store, private-field exclusion, refused methods/query/path
  options, real page/client/API composition and unchanged server rows. The
  composition separately records three passing real Twig/current-script/native
  GET groups in a simulated DOM. The owned server stops and schema is dropped.
- 15 exact Home-script/Twig-content simulated DOM groups cover three prefixes,
  literal rendering, exact UTC, missing states, full Unicode length, retained
  results on failed/malformed refresh, duplicate suppression, no polling,
  disposal and independence from a failed playthrough scope.
- Existing editor suite: 19 tests, 378 assertions. The earlier 13 Home event-type
  and 11 word-cloud DOM scenarios pass. Both changed PHP files lint; JavaScript
  syntax and whitespace checks pass. No repository tests, dependencies or
  schema changes are added.

The read uses the existing primary-key order and bounded release fields; it
does not materialize full diagnostic JSON or traverse server rows. No capacity
benchmark is claimed.

The authorized fallback was used while the UI worker was quota-limited.
Simulated DOM/HTTP checks are not real-browser responsive, keyboard or
Back/reload acceptance. Those gates, independent review and target integration
remain open. No production deployment, merge, heard audio or game/rig test.

Base: draft #209, `2dc720d0fb93675f1cc42c7e89f267fbca68600c`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.

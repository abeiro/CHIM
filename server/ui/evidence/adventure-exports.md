# Complete bounded native Adventure CSV

The Adventure Log now offers Current Day and Entire Adventure Log CSV downloads.
The API implements the native completeness contract in
`adventure-export-contract.md`. It does not copy the donor's latest-UTC fallback,
fractional-second exclusion or invalid-date normalization.

## Implementation

- GET `event-calendar/export` requires an explicit existing canonical playthrough,
  UTC/game clock and day/all range. Day reuses strict calendar window validation.
  All accepts no date, page or search filters. Both share the existing eight-type
  happened-event predicate and stable chronological order with the readers.
- Counts, byte/reference preflight, complete rows and catalog labels share one
  own read-only snapshot. Caller transactions are refused/preserved. No producer,
  worker, schema, index, provider, dependency or runtime configuration changes.
- Text, every participant identity/role and current names are complete, rather
  than the 4000/12/64/255 display previews. Arbitrary participant/payload metadata
  is excluded. Unresolved identities and unavailable lists remain explicit;
  foreign-playthrough location names remain withheld. Native game time is
  derived from stored ticks with the existing clock; UTC retains microseconds.
- Resource limits: 5000 events, 10000 participant entries, 8 MiB combined stored
  source and unique current-name bytes, 16 MiB serialized CSV. SQL preflights
  source/reference budgets before full row reads; name batches are byte-checked
  before fetching names. The serialized-byte preflight counts JSON escaping and
  repeated-name expansion before constructing each participant JSON field.
- The full file is checked in a private temporary stream (1 MiB memory threshold)
  before response headers. Every row's written length must match its preflight;
  writes/flush/seek/length are checked. Exceptions close the stream. The database
  snapshot is released before transferring the completed file. No persistent
  asset, browser Blob or current-page-only substitute is used.
- Oversize refusals are 409 JSON without an attachment. Other generation failures
  use the existing fixed 500 response/log marker. A transport failure after
  headers logs a fixed marker without appending JSON. Programmatic HTTP byte
  checks do not prove successful native browser file transfer.
- UTF-8 BOM and CRLF CSV contain explicit scope/clock/range/selection/current-name
  metadata per record. Participant JSON retains exact identity strings. Formula
  and apostrophe escaping is reversible; numeric IDs must be imported as text
  by spreadsheet tools. Full API/escaping details are in the editing README.
- UI links preserve scope and the actual selected UTC/native day, omit paging
  filters, and expose coverage/limits. They are normal navigation links and do
  not claim download success. Each click requests a fresh complete snapshot.

## Validation

Scratch evidence: `artifacts/chevo-web-adventure-export-api/` outside Git.
Passed: 2438 database assertions, 59 owned HTTP checks, 29 simulated DOM groups,
15 HTTP/composed DOM groups, and the existing editor suite (19 tests,
378 assertions), plus three changed PHP lints, JavaScript syntax and diff checks.
Full results are recorded in the scratch JSON outputs.

- PostgreSQL and SQLite probes include all prior month/day/presentation checks
  plus parsed full CSV comparisons beyond every preview bound, 1001-row days,
  complete all-range order, both clocks/epoch, exact UTC final microseconds,
  inactive/foreign scope, shared/owned/missing/foreign locations, explicit current
  labels, unavailable lists, private-field exclusion, exact oversized IDs and
  native ticks, empty exports and reversible formula/quote/newline/Unicode cells.
- Exact 5000 events, 10000 participants, 8 MiB source and combined-name budget,
  and 16 MiB CSV succeed. Above-limit requests refuse whole; repeated control-
  character names exercise expansion refusal before large JSON allocation.
  Invalid stored timestamp/UTF-8 probes cover SQLite legacy values. Open, BOM,
  header, partial-row, flush and length failures close streams and release reads.
- A PostgreSQL concurrent connection inserts a fixture event and renames a
  catalog entry after the export's first scope read. The current repeatable-read
  file retains its prior count/name; the next export sees both committed changes.
- Probes run with an explicit 128 MiB PHP memory limit. Recorded tracked peaks
  are fixture observations, not operating-system RSS or production capacity proof.
  Source/name scans and bounded full-row materialization still consume request
  resources; over-limit larger logs require a smaller scope or a future export
  design, not an unbounded synchronous request.
- Real owned PostgreSQL HTTP checks cover attachments and counts, full fields,
  no-store/length/BOM, both clocks/day/all/empty scopes, validation/path/method/
  count refusals, and partial-write/flush failures returning fixed JSON without
  attachment headers at three mount prefixes. Owned event/catalog rows and
  shared rows remain unchanged; child server stops and owned schema is dropped.
- Simulated DOM checks cover preceding calendar/presentation behavior and the
  scoped download URLs, actual selected clock/day, absence of paging filters,
  visible limits, no automatic export reads and refusal to expose a current-day
  link for foreign data. PHP/Twig/assets and both clocks also compose against
  real isolated read APIs at three mounts. These checks passed on the implemented
  logic; the final stream-warning suppression was also rechecked through the
  real owned HTTP generation/failure cases and changed PHP lints.

## Remaining limits

This exports native recorded observations, not every donor event category or a
raw database backup. Missing progression, quest, death, combat/lifecycle producer
parity remains unproven as detailed in the donor coverage table. Oversize exports
are explicitly unavailable under this synchronous contract. The official Windows
browser policy still prevents real browser transfer/layout/keyboard acceptance;
no bypass or independent review is claimed. The user-authorized implementation
fallback was used while the UI worker was quota-limited. No game/rig test,
production deployment or merge occurred.

Base: export contract draft #198, `7dc4d5693f8e1caf79a433afe1bfb39364007393`.
Latest fetched unstable is `3a810f24c20d745774271be85e75f4a095bc5e44`;
integration with that target remains unverified. Collaborator runtime and branches
remain untouched.

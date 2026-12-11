# Adventure downloads: verified donor behavior and native contract

This is the original donor-defect audit and native acceptance contract from
draft #198. The subsequent implementation and evidence are recorded in
`adventure-exports.md`; browser transfer and full donor producer parity remain open.

## Exact-source donor replay

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`, clean
`ui/adventurelog.php`. The replay extracted `handle_csv_export()` unchanged,
imported its global date classes into an isolated namespace and replaced only
database/header functions with synthetic query/result/header stubs. It ran the
actual handler, including its exit path. No donor database or live runtime ran.

Four cases establish:

1. `export=csv` with Tamrielic year/month/day and even an explicit
   `tamrielic=true` ignores the game selection. Without `date`, the handler
   asks for the latest UTC event date and exports that UTC day. The actual
   Current Date form also omits Tamrielic mode/day when building export options.
   A separate replay of that unchanged form-option builder confirms it forwards
   only export/month/year for the synthetic Tamrielic selection.
2. `date=2026-11-01` uses an inclusive UTC range ending at 23:59:59. Events in
   the remaining fractional second are excluded. Native exports must use the
   calendar's half-open next-midnight boundary, preserving microseconds.
3. `export=all_csv` ignores the supplied date/clock and exports the entire donor
   schema. Native scope must instead be an explicit existing playthrough UUID;
   never infer that the current display page or active timeline is the full log.
4. `date=2026-02-31` passes the donor's format-only check and normalizes to March
   rather than failing. Native exports must reuse strict calendar validation.

The replay used empty event results to observe control flow/queries/headers.
It does not prove donor row formatting or actual CSV transfer. Extracted function
UTF-8 SHA-256: `2a7365c31a35a3f2e7fd1f051812a71dab830a4a5c250cfbe68af404ce92309f`.
Artifacts: `artifacts/chevo-web-adventure-export-contract/` outside Git, including
the extracted-function harness, four captured query/header results and summary.

## Type coverage must remain explicit

Fifteen pure calls to the current `ContextEventInput::fromArray()` confirm that
none of the donor's 15 literal type names is an accepted native alias. This is
not proof that every conceptual observation is absent. Native typed narrative
and physical facts can cover related events without a literal alias.

| Donor types | Native relationship; acceptance boundary |
| --- | --- |
| `im_alive` | No equivalent narrative event verified. Registration/liveness is not itself an Adventure record. |
| `chat`, `rechat`, `inputtext`, `ginputtext` | Native dialogue, ambient and menu dialogue are related observations; no one-to-one replay of donor routing/text semantics has been established. Export stored happened lines, not pending provider attempts. |
| `infoaction` | Native NPC/player actions and location observations carry stored narrative. Do not reinterpret arbitrary donor prose as a typed physical fact. |
| `rpg_word`, `rpg_lvlup` | No dedicated progression observation verified by this server contract. |
| `quest` | No dedicated quest observation producer/projection verified here. |
| `itemfound` | Native validated transfer/equipment facts are not proof of the donor discovery event. |
| `goodnight`, `goodmorning` | Native `time.skip` can narrate waiting/sleeping, but that does not establish exact donor wake/sleep lifecycle parity. |
| `death` | No dedicated death observation verified here. |
| `combatendmighty`, `combatend` | No dedicated combat-outcome observation verified here. |

`ContextEventType.php` defines nine native types. The existing calendar selects
eight, excluding memory recall and non-happened dialogue statuses. It also
includes native book reads, which are absent from the donor whitelist.
`NarrativeText.php` writes native action/location/time-skip narrative at record
time; `BookManager.php` writes book-read narrative. Export stored text exactly;
do not regenerate history using current NPC state or apply donor location-prose
regexes to native narrative. Missing producer coverage remains an owner boundary,
not an excuse to fabricate records or claim exact donor parity.

## Native implementation contract

The implementation follows this contract; delivery evidence is recorded separately.

- One GET download route under `event-calendar`, with explicit existing
  playthrough, `clock=utc|game` and `range=day|all`. Day requires the same strict
  UTC date or canonical game day as the day reader. All accepts no day/date,
  paging, search or hidden filter options. Extra paths/options and writes fail.
- Share the existing happened-event predicate and window validation, rather than
  copying a second list of types/statuses. All includes every eligible record in
  that playthrough; clock controls stable order. UTC order is recorded time/ID;
  game order is game time/tick/ID. A day uses the exact displayed clock window.
- Scope existence, rows and current catalog labels must share one own read-only
  snapshot. Refuse and preserve caller transactions. No active-scope fallback,
  provider call, history rewrite, producer, worker, schema or index change.
- Produce a complete scoped native narrative CSV: full stored string text,
  every participant identity/role with current labels, recorded location identity
  and permitted current label, native game date/time and microsecond UTC time.
  Include stable event/timeline IDs and scope/clock/selection/label provenance.
  Missing/unresolved values remain explicit; foreign-playthrough location names
  stay withheld. Do not confuse a curated export with a raw payload/metadata dump.
- The 4000-text, 12-person, 64-role and 255-name display previews cannot be used
  as full export data. No current-page-only download or silent field shortening.
  Spreadsheet formula escaping must be explicit and reversible. Preserve exact
  identifier strings in the file; spreadsheet numeric coercion is not proof of
  file corruption or a license to round IDs in server code.
- Build and validate the complete file before sending attachment headers. Use
  a private temporary stream with automatic cleanup and a small memory threshold;
  do not accumulate a whole-file browser Blob, publish persistent assets or send
  a truncated success file after a size/query/write failure. Release the database
  snapshot before transferring the already completed file. Failure logs use fixed
  markers without private text, identities, filenames or database errors.
- Initial bounded synchronous contract: at most 5000 eligible events, 10000
  participant entries, 8 MiB combined source/current-label bytes and 16 MiB
  serialized CSV. Check count/source/reference budgets before materializing full
  rows and label byte budgets before fetching names. Check file writes/length.
  Exceeding any bound must refuse the whole export explicitly, with no attachment;
  never relabel a partial file as Entire Adventure Log. No new configuration or
  background service is needed. These initial bounds are now implemented and
  checked by the subsequent probes; larger logs remain an explicit refusal.
- Only expose Current Day / Entire Adventure Log controls once the corresponding
  API is verified. Labels must state native recorded-event coverage and bounds;
  a normal link/form download must not announce success before transfer proof.

## Required evidence for that implementation

Extend the existing isolated probes, without adding repository test files:
field-by-field parsed CSV comparison for complete text/people/roles/names beyond
preview bounds; more than one display page; both clocks and exact fractional
boundaries; native game day zero; all-range order and foreign-scope exclusion;
current-label provenance and missing/unresolved/foreign locations; commas,
quotes, Unicode/newlines and formula-like text; exact large IDs; header-only
empty exports; invalid queries/methods/paths; caller transaction preservation;
every budget at/above its boundary; failed preflight/write without attachment;
and unchanged complete event/catalog rows. Check memory under an explicit
bounded probe limit, not only an unlimited local runtime. Verify own-schema
cleanup and mount-aware UI/API composition. Real browser transfer, visual/
keyboard acceptance and independent review remain separate gates.

The original audit introduced no product code and ran no export endpoint. It established
four exact-handler control-flow defects/behaviors, the actual form-option
forwarding gap and 15 native alias refusals.
Base is presentation draft #197, `710fd34ddf25fcb8a1464cfc30a9ff0c8875c736`;
latest fetched unstable remains `3a810f24c20d745774271be85e75f4a095bc5e44`.
No merge, production deployment or target integration is claimed.

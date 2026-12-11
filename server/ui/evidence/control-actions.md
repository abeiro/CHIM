# Control Panel actions and evidence

Reference: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
The eight ordinary tabs and default Server Logs come from
`ui/control_panel.php:160-179`. The conditional Database Manager is an external
installation-dependent destination, not a ninth unconditional tab.

The CHIM 4 entry is `/ui/?section=control`. Request Logs uses `tab=requests`.
The six other ordinary destinations show explicit unported status; they do
not load NPC data or invent metrics. This is not acceptance of those gaps.

| Destination and donor actions | Owning source / current boundary | Delivery state |
| --- | --- | --- |
| Server Logs: debugger/log views | Donor external dashboard iframe; no CHIM 4 scoped file-log reader | Unported; no external legacy service is embedded. |
| Request Logs: ID, UTC time, connector/model, status, tokens, URL, request/result View dialogs, error | Donor `ui/request_logs.php:627-730`; `/edit/llm-request-log` | Dedicated adapter, source/API/VM/HTTP checked. |
| Request Logs: Previous/Next, Limit 100/200, refresh | Same read API, descending ID and bounded pages | Implemented; root and nested installation paths checked. |
| Request Logs: Clear Log | Donor destructive cleanlog handler; entity is read-only | Disabled with an explanation. A scoped deletion/retention and recovery policy is required. |
| Oghma Audit: audited/matched/typical-time/fallback counters; status filters, pages; conversation input, knowledge used; grounding/access/fallback/settings/checksum details | Donor `ui/oghma_audit.php:116-159`; Oghma entities hold articles/additions, not this audit history | Requires real recorded provenance and bounded read/aggregate endpoints. Article content cannot substitute for a trace. |
| Relationship Logs: refresh, directed pair, affinity, type and source | The donor page reads provider attempts, while its relationship event trigger records committed changes. CHIM 4 records learned changes when it issues a checkpoint and reads only the applied checkpoint chain. | Bounded, read-only history of the active playthrough. |
| Cost Breakdown: today/date/ISO-week filters, request-type chart/total | Donor `ui/audit.php`; native `/edit/cost-breakdown` reads logged amounts and purposes | USD total with an interactive purpose pie, a breakdown, and separate counts for missing costs and recorded zeros. Periods use UTC. |
| Response Queue: list, delivery state and payload | Donor `ui/index.php?table=responselog`; `/edit/message-queue` | Dedicated read adapter preserves pending/completed/delivered/cancelled/expired states and both payloads. It does not consume a message. No reset/retry/delete API. |
| Audio & Image Cache: audio name/type/size/time/playback, folder link; gallery embedding/link | Donor `ui/cache_browser.php:118-165`; TTS Studio samples are a separate store | Local read-only inventory of published audio metadata. Playback and image browsing require separate owned-asset contracts. |
| Playthrough Management: overview/selection, save-current copy, restore/delete confirmation dialogs; storage settings, preview and confirmed cleanup | Donor `ui/playthrough_manager.php` and optional shared dashboard manager; `/edit/playthrough` and `/edit/save-point` are reads | Existing record reads do not implement timeline administration. Retention requires preview scope, expiry, batch limits, active/pending protection and recovery. No legacy cleanup worker is transplanted. |
| Conditional Database Manager: access, manual backup/download/restore, maintenance, factory reset, automatic backup enable/count/download/restore/delete, import, migration-version resets | Donor `ui/import_db.php:1099-1406` or external manager | No matching CHIM 4 administration/recovery contract. No conditional manager link or database operation is fabricated. |

The omitted standalone retention script is audited in `retention-contract.md`.
Its event-age control is preview-only: donor retention never deletes events.
Protection, policy, expiring preview/run and hourly maintenance remain missing
native contracts; no donor profile_id is mapped to an NPC profile.

## Request Logs implementation

The adapter reads existing log rows; it never runs, replays, clears or edits a
request. Request and Result dialogs fetch the selected row afresh. Closing or
opening another payload invalidates late responses. Payload text uses
`textContent`; table values are escaped, and endpoint URLs are text rather than
executable links. Prompts/results may contain private playthrough text. This is
not a new redaction or log-export boundary.

The model's UTC timestamp type and saved driver snapshot supply the time,
connector label/model and URL. Null token counts display as unavailable; zero
remains zero. Status is the recorded LLM status, not game delivery or spoken
acceptance. The current driver snapshot excludes its API-key property; this
adapter does not promise to sanitize arbitrary text supplied inside a prompt.

Validation used an isolated migrated database with 101 disposable log rows.
The exact-source VM renderer and payload callbacks checked 100/200 limits,
paging, HTML-looking table values, payload text, null/zero counts, invalid IDs,
empty/read-error states and superseded payload reads. All requests were GET.
Thirty-three HTTP page/asset checks passed across root, `/chevo`, `/review/nested`;
the default remains Server Logs and the six other gaps are explicit. A real
DELETE probe returned 405 and list rows remained unchanged. Shared legacy-link
VM checks, JavaScript/PHP syntax and whitespace passed. No new test files were
committed and no provider requests, deployment or gameplay operations occurred.

VM probes use small element doubles and are not DOM/browser tests. Screenshots,
1440/768/390 layout, native dialog focus/Escape, keyboard navigation and actual
browser Back/reload remain unverified. This table audits Control Panel only;
it does not complete the full donor subordinate-action inventory or full port.

## Response Queue

Response Queue now uses the read-only edit API. The game delivery endpoint is
not used: reading it would consume delivery. The table preserves ascending ID
order and adds bounded 100/200-row pages; View shows the full stored record.
See [queue evidence](response-queue.md) for state semantics and unchanged-row checks.

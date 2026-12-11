# Maintenance command contracts

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces four more command-support files and their out-of-UI event helper.
Together with the seven dynamic-profile handlers, these are 11 distinct files
from the 41-file command-support inventory, not acceptance of all 41.

| Command | Actual donor mutation and native boundary |
| --- | --- |
| ui/cmd/reset_responselog.php | Marks every response unsent, then deletes every response with empty text. It is replay plus deletion, not merely refreshing the queue display. The DROP/CREATE text is commented and does not execute. Native message states and delivery ownership cannot be represented by resetting a legacy sent bit. |
| ui/cmd/deleteRow.php | Constructs a delete using GET table/rowid and redirects to that table. Deleting memory_summary additionally calls the legacy vector helper. This is not a bounded native entity deletion/reconciliation API. The empty memory branch adds no cleanup. |
| ui/cmd/action_delete_event.php | Requires POST and a positive row ID, then delegates to the shared visible-event helper. It is distinct from the NPC recipient-history handler. |
| ui/cmd/action_delete_recent_events.php | Requires POST and accepts counts 5/10/20/50/100, then delegates to the shared helper, which accepts only 20/50/100. No posted type filter is forwarded. |

`lib/eventlog_helper.php` selects latest visible events by game time, timestamp,
local timestamp and row ID before issuing a row-ID delete. It uses its visibility
policy, not an explicit NPC/playthrough scope supplied by these wrappers. The
inspected helper has no transaction or revision witness around selection/deletion.
Its reported deleted_count is the selected target count, not an affected-row
result. Single-row deletion checks visibility first and handles missing rows as
successful zero-deletion outcomes.

## Evidence

All five source files have pinned SHA-256 hashes in external
`chevo-web-maintenance-command-contract/source-results.json`. The active reset
statements were distinguished from commented DDL. Extracted event helpers ran in
an isolated PHP process with a stub visibility clause and fake database:

- Counts 5/10 fail before database work despite passing the wrapper's allowlist.
- Bulk deletion reports success and two deletions when the fake delete query
  returns false. This is a bounded false-return probe, not a claim that every
  real database error takes that path.
- A missing single event reports success with zero deletions.
- A single-row delete propagates the fake deletion failure.

No SQL was executed, real row deleted, queue reset, vector helper loaded or full
donor bootstrap run. `helper-results.json` retains those four outcomes.

## Native ownership

Current EntityCatalog marks context-event and message-queue read-only. The native
queue's scoped cancellation/expiry methods are runtime lifecycle operations, not
an administrative replay/reset contract. Event deletion additionally needs shared
recipient, memory/worker reconciliation and recovery ownership; see
`npc-event-history-contract.md`. Request-log retention is separate again; see
`control-actions.md`. Existing owner-plan decisions remain pending. Do not port
generic table/row SQL or treat a hidden UI row as successful deletion.

Independent review, browser acceptance and real native maintenance contracts
remain open. This adds evidence only, without product mutations, merge or deploy.

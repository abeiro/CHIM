# NPC recent events and authored-event boundary

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
Standalone `ui/js/npc_event_history.js` is loaded by npc_master.php at line 1970.
It was excluded by the original PHP/HTML candidate scanner. Its backend is
`ui/api/chim_npc_manager.php`, distinct from profile-version history.

## Newly identified donor workflow

| Action | Donor behavior | Native boundary |
| --- | --- | --- |
| Open/Refresh Recent Events | operation=history returns up to 100 recent events routed to the NPC, ordered by game time, timestamp, local time and row ID. Shows type, text, recipients and game/UTC dates. | The scoped Roleplay Events reader exists, but not an integrated exact-NPC recent-events projection. Native participants are character IDs, not pipe-delimited names. Profile-version/save snapshots do not supply this list. |
| Event-type filter | Uses 15 allowed narrative types, persisted Event Log hidden types and per-type counts for this NPC. | Native type vocabulary and visibility policy differ. The global event-type aggregate is not an NPC-scoped type count. Do not silently translate legacy types or filter a single fetched page as if it were the complete history. |
| Recipient search/add/remove | Debounced search returns ten choices; the viewed NPC remains selected and optional recipients may be removed. Backend accepts at most 12 NPCs including the viewed NPC and resolves current names. | Needs exact selected playthrough and native character identities, eligibility and a bounded selection/read contract. Current-name matching is not recipient ownership. |
| Inject Event | Submits trimmed text up to 4000 characters and recipient IDs. Backend stores a parenthesized inputtext event with sess=npc_editor, latest known game clock, incremented timestamp and a shared name audience, even off-scene. | No equivalent authored-context administration contract. The game observation ingest route has its own active-playthrough, event validation, reference resolution, hooks and recording semantics. It must not be used to impersonate an observation or arbitrarily edit historical context. |
| Delete one event | Checks availability in the NPC history and delegates deletion; the UI warns that a shared event disappears from every listed recipient. | Native context-event edit API is read-only. Deletion needs shared-recipient scope, derived memory/worker reconciliation, active/pending protection, current-value guards and recovery. Hiding a row would not implement this operation. |

The donor widget loads on demand through its returned load method. Source
inspection is not evidence that every control was visible or executed in a
browser. Its controls and requests were absent from the 114-row candidate set;
do not change that set's historical count or claim its classification already
covered this script.

## Preserve native event ownership

`AbstractContextEvent` stores playthrough identity, game clocks, immutable tracing
payload, resolved character participants and location identity. Its comment
distinguishes game time from server audit time. The edit catalog advertises only
list/read. The normal `/context/event` route runs extension event hooks,
validates a game request, checks the active playthrough and records through
ContextManager. That is an existing producer path, not a promise of authored
off-scene events, historical edits or deletion recovery.

The active dialogue/context owner is #175 at
`422357b8fb5ea3686a868e4d41df2dea6b9732e9`; its recency/history changes are
preserved and not integrated here. No event, worker cursor, memory, actor or
game state is changed by this audit.

The user was asked whether authored-event mutations should remain blocked on
the event owner or also receive a separate implementation plan. No answer is
assumed and no owner message has been sent. A plan must distinguish a bounded
exact-NPC read projection from authored injection/deletion and settle scope,
clock/rewind, provenance, audience, prompt consumption, reconciliation,
idempotency/unknown outcomes and recovery with that owner.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-npc-event-history-contract` in CHIM.
Six GET-only root/nested checks confirm read-only context-event operations and
record-key refusal (400) of the unsupported /npc/1/history path. No event content
or private record values are retained. A pure ContextEventInput validation
probe rejects the donor injection envelope without database boot; it does not
prove a complete authored-event validator or execute a game-ingest request.

Donor UI/backend and native ingestion were source-inspected, not data-replayed
or integration-tested here. No product code, test/dependency, worker, provider,
production deployment, merge, browser or native-game acceptance changes.

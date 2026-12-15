# Background Life runtime prerequisites

Donor source: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This audits its seven `ui/api/background_life_*.php` endpoints and their
supporting libraries. It does not accept the complete subordinate UI inventory
or deliver a Background Life subsystem.

## Donor actions and missing native contracts

| Donor endpoint / action | Source behavior | Native boundary |
| --- | --- | --- |
| dashboard GET; show all coordinates | `background_life_dashboard.php` calls `chimBglDashboardPayload`. It combines enrollment, latest `bgl_history` activity, `metadata.last_coords`, portraits, passive map markers and a map image. | Native location catalog/markers describe locations, not a Background Life roster, NPC position history or that image's coordinate calibration. Preserve worldspace and observed-time provenance; missing positions are not zero coordinates. |
| dashboard POST save_settings | Writes normalized `BGL_TRIGGER_HOURS`. | No verified native Background Life scheduler consumer. Saving a similarly named configuration value would not activate simulation. |
| npc GET list/status | Reads enrolled NPCs and latest activity; resolves donor NPCs by RefID/name. | Native actor associations and NPC IDs are separate. No native enrollment/status projection verified. Names and placed IDs cannot substitute for a reviewed active actor/playthrough identity. |
| npc POST enable/disable/toggle | Writes `extended_data.background_life_enabled`; toggles auto_actions via `background_life_commands`, send_letters via `background_life_letters`, hourly_tracking via `metadata.gps_track`. | Generic JSON editing is not a native scheduler/tracking contract. Native `NpcDataKeys` documents one writer per key and save-load restoration of both JSON columns. Do not create competing key writers or promise execution from persisted booleans. |
| request POST action/letter/track/track_all | Per-NPC actions require enrollment; supporting `background_life_requests.php` starts CLI processes for requests/tracking. | Native worker scheduling and message delivery are different systems. Missing execution, acknowledgement, cancellation/idempotency, active identity and recovery contracts prevent these controls. Do not transplant subprocess launchers or treat successful enqueue as completed game action. |
| npc_create GET options / POST create | `background_life_npc_creation.php` creates a game NPC, waits for a spawn status and registration/RefID, then writes role commands and enrollment/tracking metadata. | Ordinary NPC row creation and biography template creation do not spawn a game actor. Needs a runtime-owned spawn/registration/partial-failure contract and native acceptance; no spawn is attempted by this audit. |
| history GET | Pages `bgl_history`, exact NPC-name and text filters; orders game time, timestamp and row ID descending. Returns activity categories, game/server dates, NPC choices/counts and latest row ID. | Native context events are observations, not verified simulation history. Need an actual activity producer and scoped stable identities before adapting history, counts, filters or live refresh. |
| npc_detail GET | Reads latest 20 activities plus latest 20 letters and 20 other diary entries from `diarylog`, selected using donor name matching. | Native memory summaries, relationship current state and gameplay snapshots are not diary letters/thoughts. Need durable entry ownership, exact participants, scope and pagination; no name-substring ownership inference. |
| rumors GET current/outdated | Reads `rumors`; expiry uses each entry's game timestamp plus lifetime in game days against the latest event-log clock. Supplies hold choices. | Ported to Dynamic Oghma: rumors are `core_oghma_update` facts with an expiry (`expires_gamets`, extended by renewals), listed on Oghma Infinium → Dynamic Oghma with their expiry; `RumorManager::rumorsFor()` reads the live ones. |
| rumors POST create/update/delete | Validates hold/type/content/lifetime; create requires current game time, update changes authored fields, delete removes a row. | Ported as Add Rumor (`POST /api/v1/edit/oghma-updates/rumor`: hold or everywhere, type, text, 1 to 365 days) for the active playthrough at its current game time; it survives a load. Rumors are never edited: Suppress/Restore and Extend (a renewal) replace update and delete. |

The dashboard also has local map camera/zoom/pan/reset behavior in
`ui/js/background_life_history.js`. Those interactions can be ported only after
the map asset, projection and actual marker/actor read contract are known. A
location browser is already available separately through Home; relabelling it
as the Background Life simulation would leave the required behavior missing.

## Current native source boundaries

- `managers/RumorManager/RumorManager.php` reads the live Dynamic Oghma rumors
  that have reached an NPC (see `managers/OghmaManager/README.md`). Storage,
  expiry, rewind and authoring live there, not in Background Life.
- `workers/WorkerRegistry.php` lists extension events, memory context,
  embeddings, sources, middle-term memory and relationships. There is no core
  Background Life worker in that registry. Extensions may add workers; their
  possible existence is not evidence of donor compatibility.
- `core/entities/system/NpcDataKeys.php` distinguishes server metadata from
  generated/game documents, with individual writers. `active` is conversation
  participation, not donor Background Life enrollment. Structured Goals do not
  create a simulation loop or letter producer.
- `LocationManager` stores location/worldspace/marker identity and location
  observations; `LocationCatalogRead` exposes a bounded shared/scoped catalog.
  This does not establish tracked actor positions, travel or teleport execution.
- No dedicated rumor, Background Life or diary entity is advertised by the
  current edit catalog. This claim is limited to the inspected source and live
  isolated API, not external extensions or unpublished collaborator work.

## Decision and owner handoff boundary

The user was asked whether to retain these as gameplay-owner blockers or also
prepare a separate runtime implementation plan. No answer is assumed. No new
worker, database table, metadata key, config consumer, command or UI button is
added here. The existing unavailable destination remains explicit.

A runtime plan must name ownership for storage/expiry, enrollment/scheduling,
activity/diary production, actor tracking/spawn/delivery and map assets. It must
settle playthrough/save-load/rewind scope, exact actor identity, bounded reads,
guarded writes, unknown outcomes and recovery before UI adapters can be built.
Rumor authoring may be planned separately from simulation, but it still needs
the runtime owner's storage and prompt-consumption contract. No owner message
has been sent. Preserve the active dialogue/context owner's work.

## Evidence and limits

Controller artifacts: `artifacts/chim-web-background-life-contract` in CHIM.
Fifteen GET-only checks across root, `/chim` and nested mounts confirm native
catalog shape, absent dedicated rumor/Background Life/history edit routes and
the independently available location catalog. No private record content is
retained. Three pure calls to the actual rumor placeholder return `[]` without
application autoload, database, provider or worker boot. These prove placeholder
behavior, not a functioning rumor catalog or expiry implementation.

Donor endpoints/libraries were source-inspected, not executed. No donor database
replay, producer integration, map rendering, browser or game acceptance occurred.
No product code, test/dependency, runtime setting, worker, deployment or merge
changes. This is an endpoint-level contract audit, not complete feature parity.

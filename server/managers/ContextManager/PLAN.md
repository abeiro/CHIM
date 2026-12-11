# ContextManager Plan

## Objective

Create a context subsystem that records meaningful game events and builds a
stable, relevant context for dialogue generation.

The context belongs to one `playthrough_id`. Every event must preserve the
ordering values `gamets` (game time) and `gametm` (PC clock tie-breaker); these values are required even when
the event is recorded without any resolved references.

The ContextManager coordinates event storage and context assembly. It does not
own long-term memories, Skyrim knowledge, rumors, world state, NPC actions, or
prompt formatting. Those responsibilities belong to their respective managers.

## Initial event taxonomy

The first implementation starts with a small, new taxonomy. The legacy event
names are reference material only and are not migrated one-to-one.

| Event type | Purpose |
|---|---|
| `dialogue` | Dialogue generated or received for an NPC interaction. |
| `ambient_dialogue` | Game-authored lines the player did not ask for (barks, overheard talk). Always spoken. |
| `menu_dialogue` | The player's conversation with an NPC through the vanilla dialogue menu, one event per line. Always spoken. |
| `location` | The player or relevant scene changed location. |
| `npc.action` | An action performed by an NPC. |
| `player.action` | An action performed by the player. |

`quest` is intentionally out of scope for the first version.

More event types may be added through an explicit allowlist. Unknown event
types must be rejected rather than silently stored.

## Dialogue state

The `dialogue` event type must not encode its lifecycle in the event type.
Dialogue lifecycle is stored in a separate field:

```text
dialogue_status
```

Initial values:

```text
pending
spoken
cancelled
```

Meaning:

- `pending`: the dialogue was registered but has not been confirmed as spoken;
- `spoken`: the game confirmed playback, or the dialogue was deliberately
  treated as spoken for an anticipatory `rechat` flow;
- `cancelled`: the dialogue was superseded and must not be treated as pending
  context.

`ambient_dialogue` does not use a pending lifecycle. It is stored as
`spoken` at creation time.

The event record may include metadata explaining how a dialogue became spoken:

```json
{
  "speech_confirmation": "confirmed"
}
```

or:

```json
{
  "speech_confirmation": "assumed",
  "reason": "rechat_prefetch"
}
```

This keeps the state model small while preserving the distinction between
confirmed and assumed playback.

## Proposed event table

Create:

```text
core_context_event
```

Required fields:

```text
id
playthrough_id
event_type
gamets
gametm
recorded_at
dialogue_status
characters_present
location
party
payload
context_metadata
request_id
chain_id
updated_at
```

`dialogue_status` may be nullable for non-dialogue events, or use a
non-dialogue value such as `not_applicable`; the implementation should choose
one convention consistently.

The table must index at least:

```text
(playthrough_id, gametm)
(playthrough_id, event_type, gametm)
(playthrough_id, dialogue_status, gametm)
(request_id)
(chain_id)
```

`gamets` and `gametm` must be stored as `BIGINT`, validated as non-negative
integers, and never replaced by server time. In-game chronology is ordered
lexicographically by the pair `(gamets, gametm)`. `gamets` is the major
component: Skyrim's `GameDaysPassed` × 10,000,000 as an integer (the old CHIM
scale), not seconds; `gamets` × 0.0000024 gives game hours. `gametm` is the
PC's monotonic clock (`std::chrono::high_resolution_clock`) in nanoseconds
since boot, taken when the event happened. It is not game time: it only breaks
ties within one `gamets` and resets on reboot:

```sql
ORDER BY gamets DESC, gametm DESC
```

`recorded_at` is an additional server audit timestamp, not a substitute for
game time. Queries must not order by `gametm` alone.

## Stable references

Historical context must use stable identifiers instead of runtime IDs.

`characters_present` and `party` store `character_id` values resolved through
the [ReferenceResolver](/var/www/html/chevo/managers/ReferenceResolver/).

Example:

```json
{
  "characters": [
    {"character_id": 42, "role": "speaker"},
    {"character_id": 71, "role": "listener"}
  ]
}
```

`location` stores a stable location identifier supplied by the future
LocationManager. The ContextManager must not implement location resolution
itself.

Example:

```json
{
  "location_id": 12
}
```

The original RIDs may remain in the original payload or resolution metadata
for diagnostics, but they are not the historical identity of a character.

## Original payload and unresolved references

The original event payload is retained for traceability and possible
reprocessing. It is not the normalized context representation.

References that cannot be resolved when the event arrives must not be silently
dropped. Store them in metadata, for example:

```json
{
  "unresolved_references": [
    {
      "reference_type": "actor",
      "rid": "FF000014",
      "field": "characters_present"
    }
  ]
}
```

The event remains stored and a later resolver pass may populate the stable
identifier.

## PHP components

Create the following contracts and value objects under `managers/ContextManager`:

```text
ContextManager.php
ContextEventType.php
DialogueStatus.php
ContextEvent.php
ContextEventInput.php
DialogueContext.php
SpeechConfirmation.php
UnresolvedContextReference.php
ContextEventRepository.php
```

The main manager should expose operations equivalent to:

```text
record(event)
markDialogueSpoken(eventId, confirmation)
cancelDialogue(eventId)
cancelPendingDialogueForChain(chainId)
buildContext(request)
resolvePendingReferences()
```

Event-specific normalization should be delegated to small normalizers rather
than implemented as a large conditional in `ContextManager`:

```text
DialogueEventNormalizer
AmbientDialogueEventNormalizer
LocationEventNormalizer
NpcActionEventNormalizer
PlayerActionEventNormalizer
```

## Dialogue and ambient dialogue lifecycle

Normal dialogue:

```text
dialogue received -> pending
dialogue confirmed by the game -> spoken
dialogue superseded by a new conversation -> cancelled
```

Anticipatory `rechat`:

1. Store the generated dialogue as `pending`.
2. Include it in the next dialogue context when appropriate.
3. Mark it `spoken` with `speech_confirmation = assumed` when the next
   request requires the NPC's previous line to be treated as already spoken.
4. Cancel it if the conversation changes before it is consumed.

Ambient dialogue:

```text
ambient_dialogue received -> spoken
```

It does not wait for a separate playback confirmation.

All dialogue records must retain `request_id` and `chain_id` so speculative
responses can be cancelled or related.

## Context assembly

`ContextManager::buildContext()` returns a structured `DialogueContext`, not
an LLM prompt string.

The context contains:

```text
current gamets/gametm
current location
characters present
party
recent spoken events
relevant pending dialogue
character profile input
memory input
knowledge input
rumor input
world input
available action input
```

Selection must be constrained by:

- the active `playthrough_id`;
- presence: only events the NPC witnessed;
- game time: newest first, with no score by type, location or characters;
- dialogue chain: its pending lines;
- maximum event count and token budget.

Cancelled dialogue must never be selected as active context.

## Manager integration

The ContextManager will consume explicit interfaces from:

1. `MemoryManager` — long-term character memories;
2. `OghmaManager` — Skyrim knowledge;
3. `RumorManager` — relevant rumors;
4. `WorldManager` — world, time, and environmental information;
5. `ActionsManager` — actions available to the NPC;
6. `PromptManager` — conversion of structured context into LLM messages.

The dependency direction should be:

```text
dialogue endpoint
    -> ContextManager
        -> MemoryManager
        -> OghmaManager
        -> RumorManager
        -> WorldManager
        -> ActionsManager
        -> PromptManager
```

The ContextManager must not call the LLM directly.

## Integration order

1. Define event types, dialogue status, and immutable input DTOs.
2. Add the Doctrine entity and migration for `core_context_event`.
3. Add repository queries and state-transition methods.
4. Implement stable character and location reference storage.
5. Implement the five initial event normalizers.
6. Add dialogue registration, spoken confirmation, cancellation, and rechat
   handling.
7. Implement context selection with limits and ordering by game time.
8. Add manager interfaces and compose their results.
9. Introduce `PromptManager` as the consumer of `DialogueContext`.
10. Integrate the current dialogue flow in
    [request.php](/var/www/html/chevo/api/v1/dialogue/request.php).

## Tests

The implementation must cover:

- mandatory `gamets` and `gametm` on every event;
- rejection of negative or invalid game timestamps;
- playthrough isolation;
- stable `character_id` storage;
- stable location ID storage;
- preservation of the original payload;
- unresolved-reference retention and later resolution;
- `dialogue` pending/spoken/cancelled transitions;
- `ambient_dialogue` being spoken on creation;
- cancellation of speculative `rechat` lines;
- inclusion of relevant pending dialogue;
- exclusion of cancelled dialogue;
- ordering by `gamets` and then by `gametm`;
- context limits;
- exclusion of unsupported event types, including `quest` for the MVP.

## Implementation status (2026-10-28)

Steps 1–7 are done, with tests (`tests/ContextManager`, suite `context`; the
database tests run against PostgreSQL in a temporary schema). Migration
`Version20261028170000` is applied. Steps 8–10 are done (2026-10-30): the
manager interfaces, `PromptManager` and the dialogue endpoint (see
"Prompt sections" below).

### Prompt sections (2026-10-30)

`DialogueContext::$sections` holds the data for the prompt, still without
text for the model: `world`, `character`, `playerBackground`, `knowledge`,
`memories`, `rumors`, `actions`, `nearbyActors`, `party`, `nearbyItems`,
`pointsOfInterest` and `history`. `DialogueContextRequest` gained `npcCharacterId`, `location`,
`nearbyActors`, `companions` and `crosshairTarget`.

- With `npcCharacterId`, history candidates are limited to `dialogue`,
  `ambient_dialogue` and `menu_dialogue` events whose `characters_present`
  include the NPC (`ContextEventDAO::findHappened`, JSONB containment).
- `history` = spoken lines plus the pending lines of the chain, in
  `gamets, gametm` order, as `{speaker, listener, text, ...}`. Names come from
  the payload, or from the `Npc` (the player is "Player").
- `character` comes from `CharacterManager`; the dynamic state is read from
  `Npc.extended_data.state` (see its README). `relationships` is not used yet.
- `world` comes from `WorldManager`; the location, passages, nearby actors and
  companions come from the `dialogue.request` body.
- `playerBackground` (2026-11-05) is the player-authored background of exactly
  `DialogueContextRequest::$playthroughId`, read once per build with
  `Playthrough::readBackground()`: the latest saved text at that read, `''`
  for an unknown playthrough, never the active playthrough's. Later edits do
  not change a built context. It is not used to choose any other section.
  Since 2026-11-24 it is read only for a resolved NPC whose request sets
  `playerBiographyEligible` (default `false`), and kept only when the stored
  `bio_known_by_all` is `true`; otherwise it is `''` before any hook.
  The dialogue route sets the flag (`playerBiographyEligible()` in
  `api/v1/dialogue/request.php`) only on a fresh turn spoken by the player to
  a resolved NPC listed in that request's own `actors.present`, while the
  prompt selection keeps `nearby_actors` and `nearby_actors.basic_summary`;
  a Rechat follow-up is never eligible, and names never count. Background
  Life and the dynamic biography worker do not set it, so their contexts carry
  no player background. The stored text and its audience are unchanged.
- The limits come from `ConfigManager` (`context.max_events`, default 30;
  `context.max_tokens`, default 2000).

The DLL sends events to `POST /api/v1/context/event` (`api/v1/context/event.php`);
the contract is in `managers/ContextManager/README.md`. The endpoint answers
synchronously with the event ID and the actors still unresolved, accepts only
the active playthrough (`409 inactive_playthrough` otherwise), and does not
accept `dialogue` events (recorded by the server) or `location_id` (assigned
by the server). A `location` event therefore needs either a `location_id`
from a server caller or a `payload.name` from the game.

Code:

- `managers/ContextManager/`: `ContextManager`, `ContextEventType`,
  `DialogueStatus`, `SpeechConfirmation`, `ContextEventInput`,
  `UnresolvedContextReference`, `DialogueContextRequest`, `DialogueContext`,
  and the normalizers in `Normalizer/`: `DialogueEventNormalizer` and
  `LocationEventNormalizer` have their own rules; `ambient_dialogue`,
  `menu_dialogue`, `npc.action`, and `player.action` use one
  `RequiredFieldsNormalizer` each, declared in `ContextManager::createDefault()`
  by the payload fields and roles they require. A new simple type needs only
  an enum case and one such line.
- Storage follows the project's entity conventions instead of a
  `ContextEventRepository`: `AbstractContextEvent` (mapping),
  `ContextEvent` (system class used by the manager), and `ContextEventDAO`.
  For the same reason there is no separate `ContextEvent` value object in
  `managers/ContextManager`.

Decisions and deviations:

- `dialogue_status` is `NULL` for events that are not dialogue.
- `menu_dialogue` was added: the player's conversations with NPCs through
  the vanilla dialogue menu, one event per line, spoken on creation like
  `ambient_dialogue`, because the player takes part. `ambient_dialogue` keeps lines the player did not ask for.
- The location is stored in a `location_id BIGINT` column instead of a JSON
  `location` field, so selection can compare it directly.
- `characters_present` is a JSON list of `{character_id, role, rid?}` and
  `party` a list of `{character_id, rid?}`. The player (`00000014`, the same
  in every game) is not an NPC: it is stored as `{player: true, role?}`
  without resolving it. The `rid` is kept only to trace
  what the game sent. A character may also be given directly by
  `character_id`, as the dialogue endpoint already has it resolved.
- The time indexes are `(playthrough_id, gamets, gametm)` and the same with
  `event_type` / `dialogue_status` in between, because events are ordered by
  `gamets` and then `gametm`. A partial index finds events with unresolved
  references.
- Unresolved references carry their reason. `resolvePendingReferences()`
  only retries `unknown_reference` and `unknown_plugin_prefix`, and walks the
  events by ID, so references that never resolve cannot block the others.
- `payload` is stored as JSONB: every value is kept, but object keys are
  sorted by PostgreSQL.
- Single timeline (see `managers/SaveState/PLAN.md`): loading a save deletes the
  playthrough's events after the save point and cancels its pending
  dialogue; `save.restored` reports `context_events_discarded`. Events of
  other playthroughs are left untouched.
- Selection: pending lines of the request's chain come first. The rest of
  the budget goes to the `maxEvents × 4` most recent happened events (within
  `maxAge`, when given), taken newest first until the event and token limits
  (about 4 characters of JSON per token) are reached (2026-11-14: the
  earlier score by type, chain, characters and location was removed, since
  it let old talk push out what the NPC had just witnessed). They are
  returned in game-time order.

The ReferenceResolver logs `unknown_reference` at DEBUG, so retries and
player references do not fill the log.

## Retired batches (W0, B2, B3) (2026-11-06)

W0, B2 and B3 were working names for review batches of pull requests
merged on 2026-11-05. They are not runtime modes, versions or settings:
nothing in the server checks them, and new code and comments should not use
them. Issues #36 to #39 asked to remove the parts that work against the
identity model: `core_npc` is the only canonical entity, an actor's link to
its NPC is runtime state that `npc.add` keeps up to date, `public` holds one
playthrough, and the DLL drops results that belong to an older load.

| Batch | Pull requests | What it added | Status |
|---|---|---|---|
| W0 | #19, and #20 to #26 built on it | Push-to-talk transcription and voice selection (#19), guarded save/load with operation receipts, load generation and client load ID (#20), the player background and world observations (#21, #25, #26), authored relationship settings (#22), Oghma knowledge and the background editor (#23), the dialogue load fence (#24). | The guarded save/load and the dialogue fence were replaced, in a release paired with the DLL, by a per-load session ID the DLL creates and the server echoes (#38). The rest are ordinary features and stay. |
| B2 | #28 | Actor assignments and bindings, guarded `npc.add` with a registration protocol and receipts, narrators (personas), the player's character per playthrough, and the capture-then-publish rule of the memory workers. | Narrators and the player's character were never used and are removed (`managers/SaveState/PLAN.md`). Guarded registration, assignments and bindings were removed in the paired release (#38); `npc.add` echoes `session_id` and `request_id` instead. The workers' capture-then-publish rule stays, now on the control revision and active playthrough only: it keeps a load from mixing old results into the new timeline. |
| (none) | #27 | `managers/InventoryManager`, waiting for B3 storage. | Removed: nothing called it. Its open points are in "Inventory and physical facts" below. |
| B3 | #29 to #32 | "Protocol 2" captured context events (`origin`, reference slots, ingest receipts), the `context.physical_fact` carrier, `core_physical_observation` and the inventory refresh tables. | Removed: unreachable, since the server never negotiated protocol 2 and the DLL never sent these bodies. |
| (none) | #33 to #35 | A parallel conversation model (`core_conversation*`). | Removed; the plan for group conversations is in `api/v1/dialogue/PLAN.md`. |

The "rev4" `WIRE-CONTRACT.md` cited by the B3 code never existed in this
repository. The real contract is now [`WIRE-CONTRACT.md`](./WIRE-CONTRACT.md),
and it covers the ordinary `context.event` wire, including physical facts.

Removed with B3: `CapturedEventEnvelope`, `PhysicalFactEnvelope`,
`ContextManager::ingestCaptured()`, `ingestPhysicalFact()`,
`resolveCapturedRegistration()`, `releaseClaimedHooks()`, `repairCaptured()`
and `projection()`, the captured wrappers of `ContextEvent`, the seven
captured columns of `AbstractContextEvent` and the `reference_state`
filters of `ContextEventDAO`, `ContextCaptureDAO`, `PhysicalObservationDAO`
and their entities, and the captured-hook release and repair calls of the
`memory-context` worker. `ContextManager`, `ContextEventDAO`, `ContextEvent`
and `api/v1/context/event.php` are back to what they were before B3.
Physical facts are now built on the live path instead ("Inventory and
physical facts" below); their text is written by `NarrativeText`, not by
the old `projection()`.

Migration `Version20261106120000` retires the old schema without deleting
data. It moves these tables, rows included, to schema
`chevo_retired_20261106`, and archives there every non-default value of the
dropped columns before dropping them; nothing reads them back: `core_context_reference_slot`,
`core_context_ingest_receipt`, `core_physical_observation`,
`core_inventory_observation_state`, `core_inventory_refresh`, the six
`core_conversation*` tables, `core_persona`, `core_persona_history`,
`core_player_membership_history`, `core_npc_actor_history`, the captured
columns of `core_context_event` (`operation_id`, `load_generation`,
`client_load_id`, `capture_seq`, `origin_envelope`, `reference_state`,
`recorded_hook_claimed`, whose defaults keep new rows valid),
`core_playthrough.player_character_id` / `player_context_revision` and
`core_save_point.identity_snapshot_version`, plus the guarded columns of
`core_npc_actor` and `core_timeline_control`. The old-shape
`core_physical_observation` is archived and a new one is created. The
mappings of these tables and columns are removed (`AbstractNpcActorHistory`,
`AbstractSavePoint.identity_snapshot_version`), so the test schema matches
the migrated one. The migrations that created them are not edited; the
upgrade steps are in the root README.

## Inventory and physical facts

**Today.** An NPC's current inventory has one place:
`core_npc.extended_data.inventory` (`NpcDataKeys::EXTENDED_INVENTORY`).
`Npc::findInventory()` reads it. `Npc::fetchInventoryFromGame()` asks the
game (`actor.inventory.get` through GameRpc) and returns the answer
**without storing it**. Nothing writes the key, so it is empty unless
someone put it there by hand, and the only caller of either method is the
probe `tests/npc-inventory-example.php`. Inventory is not in the dialogue
prompt.

**Intent (#39).** NPCs remember and react to items given to them, taken
from them, or equipped in front of them, including by the player ("I gave a
sword to Lydia"). Why `core_context_event` alone is not enough: the event
holds the narrative text the prompt reads, but later prompt or query
features need the structured item lists by NPC, which the detail row keeps.
Why `extended_data.inventory` is not enough: it is a current state, not a
history of who gave what to whom.

**Implemented on the server (2026-11-06).** The exact rules and examples
are in [`WIRE-CONTRACT.md`](./WIRE-CONTRACT.md), "Physical facts":

- a fact is an ordinary `npc.action` with `payload.action`
  `items_transferred` or `equipment_changed`; `PhysicalFact` validates it
  and `NarrativeText` writes its text, such as "Player gave Steel Sword x1
  to Lydia.";
- `core_context_event` is canonical; `core_physical_observation` has one
  detail row per event, written in the same transaction and removed with it
  (`ON DELETE CASCADE`), so save/load discard needs no extra code;
- `character_id` is the NPC side (the actor of an NPC to NPC transfer, with
  the target in `other_character_id`), NULL while unresolved and for the
  player's own equipment change, which takes no `target`; pending sides are
  filled by role when the context reference resolves, under the event's row
  lock and from its stored state, never replacing a stored ID; a fact whose
  actor and target resolve to the same NPC at ingest is refused; a side
  unknown at ingest that later resolves to the same NPC is kept, not
  refused or remapped;
- player facts are visible like any event, to the NPCs present and the
  party, under the `context.include.npc_action` switch.

The DLL does not send these facts yet, and nothing has been tried in the
game. A future writer refreshes `extended_data.inventory` from the plain
`actor.inventory.get`; there is no inventory snapshot kind.

**Still needed** (carried over from the removed InventoryManager README):

- the writer of `extended_data.inventory`, and when it runs;
- putting the inventory in the dialogue context and prompt: escaped like
  the rest of the prompt, at most 4000 characters, with a line saying when
  the list is partial, and a decision on invisible format characters
  (Unicode Cf) in item names, which escaping leaves in place;
- remembering that the game lists only playable items and may truncate the
  list, so a missing item does not prove the actor lacks it, and an item
  `rid` is never permission to give, take or equip without a fresh check in
  the game;
- a test with the game.

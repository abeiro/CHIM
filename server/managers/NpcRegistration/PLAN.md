# NpcRegistration

## Objective

Let the DLL register an NPC it meets in the game, so the server assigns or
finds its stable `character_id` and tells the DLL who manages that NPC.

```text
DLL  --POST /api/v1/npc/add-->  server   (rid, base_rid, plugin, name, race, gender, class)
server: rid -> plugin + refid -> existing character_id, or a new NPC
server  --WebSocket npc.add.result-->  DLL   (character_id, managed_by: "plugin")
```

The flow must be fast, so the result travels **inside the WebSocket
notification**. It does not go through the `MessageHandler` queue, and the DLL
makes no `GET /api/v1/messages/{id}` call: one HTTP request and one
WebSocket message per NPC.

For now every NPC is managed by the plugin. Later, rules will decide this
per NPC; the decision is isolated in one place so those rules can be added
without changing the flow.

## Identity

- `rid` is the FormID of the **actor reference** placed in the game. It is
  what identifies the NPC: each placed actor gets its own `character_id`,
  including generic NPCs that share one base record, such as bandits.
- `base_rid` is the FormID of the **base NPC record** (`TESNPC`). It is
  stored for information and future use, such as grouping generic NPCs or
  reading base data. It never decides the `character_id`.
- The two can come from different plugins. For example, a mod can place a
  reference whose base record is in `Skyrim.esm`. Each is decoded separately
  against the manifest.
- Leveled actors often get a base created while the game runs (`FF` prefix),
  which has no plugin and no stable identity. In that case, and whenever
  `base_rid` cannot be decoded, the base is stored as empty. This never
  rejects the registration.

## Two-step flow

### Step 1: request (synchronous, short)

`POST /api/v1/npc/add`

```json
{
  "type": "npc.add",
  "npc": {
    "rid": "0001A694",
    "base_rid": "000A2C8E",
    "plugin": "Skyrim.esm",
    "name": "Lydia",
    "race": "NordRace",
    "gender": "female",
    "class": "Housecarl"
  }
}
```

One NPC per request; there is no batch form.

The endpoint:

1. Checks the body size and JSON shape, required fields, types, and lengths.
   Field rules: `rid` must be a valid FormID (`RuntimeId::tryParse`);
   `plugin` and `name` must be non-empty; `base_rid` is optional but must be a
   valid FormID when sent; `race`, `gender`, and `class` are optional
   strings; every string has a length limit and no control characters.
   `is_essential` is an optional boolean (plugin API 1.15): whether the
   game marks the actor essential now. Unlike the descriptive fields, each
   request that sends it replaces the stored `core_npc_actor.is_essential`.
2. Responds `202 {"type":"npc.add.accepted","status":"accepted"}` and closes
   the connection, the same way as the dialogue endpoint. Nothing is
   queued or stored before the response.

Malformed input returns `400` and nothing is processed. Everything that
depends on stored data is reported in the WebSocket result, not in the HTTP
response.

### Step 2: processing (after the response is sent)

1. **Decode the rid** with `RuntimeReferenceResolver` against the active
   manifest, giving `(plugin, refid)`.
2. **Cross-check the plugin.** The canonical name of the plugin sent by the
   DLL must equal the plugin the rid decodes to. A mismatch means the
   manifest is stale or the DLL is wrong; reject it rather than store a link
   under the wrong plugin.
3. **Decode the base_rid**, if sent, into `(base_plugin, base_formid)`. If it
   cannot be decoded, both stay empty (see Identity).
4. **Find or create the NPC**, in one transaction:
   - `resolved`: reuse the existing `character_id` (`created: false`).
     **Stored values are not overwritten.** Only empty actor fields (race,
     gender, class, base) are filled in from the request; the NPC profile in
     `core_npc` is never touched.
   - `unknown_reference`: create the `core_npc` row with a new
     `character_id`, and the `core_npc_actor` link with every field from the
     request (`created: true`).
   - `ambiguous_reference`: cannot happen once `(plugin, refid)` is unique (see
     below). It is still reported if it occurs, and nothing is created.
   - `invalid_rid` / `unknown_plugin_prefix`: create nothing and report it.
     This includes runtime-created actor references (`FF` prefix). Supporting
     them is out of scope.
5. **Decide who manages the NPC** through `NpcManagementPolicy`. For now it
   always returns `plugin`.
6. **Push the result.** `NpcRegistrar`'s result is posted to notify-server's
   internal `POST /notify` endpoint as `{"message": <result>}`. notify-server
   forwards it to the connected DLL over WebSocket.

If processing fails unexpectedly, a result with `failed` status is still
pushed, with the request's `session_id` and `request_id`, so the DLL is not
left waiting when the server can still answer.

### Delivery is not stored

Because the result skips the queue, it is not stored or retried. If
notify-server is down or the DLL is disconnected at that moment, the
confirmation is lost; the server logs it as an `ERROR`. Registration keeps
its plain rules, so a later `npc.add` for the same actor finds the NPC
created by the first one (`created: false`) and answers immediately. The
paired DLL (2026-11-06) no longer resends an attempt automatically.

Every result echoes the request's top-level `session_id` and `request_id`
(issue #38). The DLL keeps one current `request_id` per agent and drops a
result of another session or an older attempt, so a load in between or a
reused `FF` rid cannot apply a stale answer. This is correlation only:
nothing is stored for either ID, there is no receipt or resend protocol,
and the guarded registration of 2026-11-05 (operation receipts, load
fences, assignments and bindings) is removed.

## Result message

What the DLL receives over WebSocket (the `type`/`data` wrapper is added by
notify-server for every direct notification):

```json
{
  "type": "notification",
  "data": {
    "type": "npc.add.result",
    "status": "managed",
    "reason": null,
    "npc": {
      "reference_type": "actor",
      "rid": "0001A694",
      "base_rid": "000A2C8E",
      "received_plugin": "Skyrim.esm",
      "plugin": "skyrim.esm",
      "reported_plugin": "Skyrim.esm",
      "refid": "0001A694",
      "base_plugin": "skyrim.esm",
      "base_formid": "000A2C8E",
      "character_id": 42,
      "created": true,
      "managed_by": "plugin"
    }
  }
}
```

- `status`: `managed` on success, `rejected` for data problems (`reason` is
  one of `invalid_rid`, `unknown_plugin_prefix`, `ambiguous_reference`,
  `plugin_mismatch`), `failed` for server errors.
- `rid` and `base_rid` are always the values the DLL sent, normalized, so the
  DLL can match the answer to its request.
- `managed_by`: `plugin` for now.
- `activation`, `active`, `activation_reason`: see "Activation" below.

## Duplicate and concurrent requests

The DLL will likely send `npc.add` every time it meets an NPC, and possibly
twice in quick succession. Registration must be idempotent:

- the same actor reference always gets the same `character_id`;
- two concurrent requests for a new actor must not create two NPCs.

This requires a **unique constraint on `core_npc_actor (plugin, refid)`**.
That also settles open decision 4 of `ReferenceResolver/PLAN.md`. The
creating transaction inserts the link. If the insert hits the unique
constraint, the transaction rolls back and the request re-reads the winning
row (`created: false`).

## Data changes (one migration)

Both tables are empty today, so these changes lose no data.

`core_npc`:

- drop `id`; `character_id` becomes the primary key, generated by the
  database (`GENERATED BY DEFAULT AS IDENTITY`). It is never computed in PHP
  (for example `MAX + 1`), so concurrent creations cannot collide.

`core_npc_actor`:

- rename `baseid` to `refid`. The column holds the reference's local FormID,
  and keeping the name `baseid` next to the new base columns would invite
  mistakes.
- primary key becomes `(plugin, refid)`. This replaces the current
  `(character_id, baseid, plugin)` key and the non-unique index from
  `Version20261028110000`. A separate index on `character_id` keeps lookups
  from an NPC to its actors fast.
- foreign key `character_id` → `core_npc (character_id)`.
- new nullable columns:
  - `base_plugin TEXT` (FK to `core_game_files`, like `plugin`);
  - `base_formid VARCHAR(16)`: the base record's local FormID, in the same
    format as `refid`;
  - `actor_class TEXT`, for `class` (`class` is a reserved word in PHP, and
    the column sits next to `race` and `gender`, which are also per-actor
    game data).

`core_npc.canonical_name` (required) is filled from `name`: trimmed, with
letter case kept. It is display data, never an identifier ("never resolve by
display name" still applies).

Code that follows from the rename: `AbstractNpcActor::$baseId` becomes
`$refId`, and `NpcActorDAO::findByPluginAndBaseId` becomes
`findByPluginAndRefId`. In the generic `ReferenceResolver` layer,
`PluginFormId::$baseId` stays as it is, because there it means the local
FormID of any reference type.

## Code layout

Following the project rule that top-level code only uses system entities:

- `managers/NpcRegistration/NpcRegistrationRequest.php`: the validated `npc`
  object from the request.
- `managers/NpcRegistration/NpcManagementPolicy.php`: one method,
  `managerFor(ReferenceResolution, NpcRegistrationRequest): string`, which
  returns `plugin` for now. It is the single place future rules go.
- `managers/NpcRegistration/NpcRegistrationResult.php`: status, reason,
  resolution, base, `character_id`, `created`, `managed_by`; `toPayload()`
  builds the result message.
- `managers/NpcRegistration/NpcRegistrar.php`: runs step 2 and returns an
  `NpcRegistrationResult`.
- `core/entities/system/Npc.php`: `registerActor(...)`, which creates the NPC
  and its actor link in one transaction and handles the unique-constraint race.
- `core/entities/system/NpcActor.php`: `fillMissingDescription(...)`, which
  only sets fields that are still empty.
- `core/dbmanager/dao/NpcDAO.php` / `NpcActorDAO.php`: the parameterized
  queries behind those methods.
- `managers/MessageHandler/Notification/HttpMessageNotifier.php`: new method
  `push(array $data): int` that posts `{"message": $data}` to the same
  internal `/notify` endpoint, reusing the existing URL, time limit, and
  answer checks.
- `bin/notify-server.php`: the direct-notification branch must skip clients
  whose WebSocket handshake has not finished. Today it writes to them too,
  which corrupts the handshake of a client that is still connecting.
- `api/v1/npc/add.php` plus the route in `api/index.php`: validation, the 202
  response, then `NpcRegistrar` and `HttpMessageNotifier::push`.

## Logging

One `INFO` line per registration: rid, base_rid, plugin, character_id,
created, managed_by, or the rejection reason, plus the number of WebSocket
clients reached. An `ERROR` line when the push fails. No full payloads.

## Implementation order

1. Migration and `Abstract*` mappings (`core_npc` key, `core_npc_actor`
   rename, new key and columns). Adapt `ReferenceResolver` to `refid` and keep
   its tests passing.
2. DAO and system entity methods for creating NPC + actor link and filling
   missing descriptions, including the concurrent-insert handling.
3. `NpcRegistrationRequest`, `NpcManagementPolicy`, `NpcRegistrationResult`,
   `NpcRegistrar`.
4. `HttpMessageNotifier::push`, the notify-server handshake fix, and the
   endpoint `POST /api/v1/npc/add` with its route.
5. Tests (below), then a manual test from the game.
6. Document the request and result message for the DLL in `README.md`.

## Required tests

- input validation: missing or invalid rid, invalid base_rid, empty name,
  wrong types, overlong fields;
- new actor: creates one `core_npc` and one `core_npc_actor` row, returns
  `created: true` and a database-generated `character_id`;
- the same actor again: same `character_id`, `created: false`, existing
  values unchanged, empty values filled in;
- base from a different plugin than the reference; base with `FF` prefix
  stored as empty without rejecting;
- actor references from a light plugin and from a normal plugin;
- rejected: unknown plugin prefix, `FF` runtime reference, plugin mismatch;
- a concurrent duplicate insert resolves to one NPC (simulated by
  pre-inserting the link between lookup and insert);
- the policy returns `plugin` and its value reaches the payload;
- the result payload keeps the received rid and base_rid and has the
  documented shape;
- the result is pushed once through the notifier, with no queued message
  (using a fake notifier);
- a failing notifier is logged and does not break the registration, and a
  repeated request then answers `created: false`;
- the existing `ReferenceResolver` tests still pass after the `refid` rename.

## Decisions taken

1. `rid` is the in-game actor reference; `base_rid` is stored as well, for
   information only.
2. `core_npc` keeps only `character_id`, as its primary key.
3. No batch requests.
4. An existing NPC is never overwritten by default; only empty fields are
   filled in. Exceptions: `activation: "manual"`, and `previous_name`, which
   overwrites the name (see "Renames" below).
5. The result is pushed directly over WebSocket, without the message queue
   or a `GET /messages/{id}` call, and echoes `session_id` and `request_id`;
   a lost confirmation is not recovered by a receipt.

## Open decision

**Storing `managed_by`.** For now the policy computes it on every request and
nothing is stored. When per-NPC overrides or rules arrive, store it on
`core_npc` as:

- `managed_by TEXT NOT NULL DEFAULT 'plugin'`: who controls the NPC
  (`plugin`, and future values such as `server` or `none`);
- `managed_by_source TEXT NOT NULL DEFAULT 'default'`: why (`default`,
  `rule`, `user`), so automatic rules never override a choice the user made
  by hand.

## Implementation status (2026-10-28)

All six steps are done; the DLL contract is in `README.md`. Migration
`Version20261028130000` is applied. Still pending: the manual test from the
game.

## Voices (2026-10-29)

`npc.add` accepts two optional fields in `npc`, named by the DLL:
`voice_id` (the voice type editor ID, lowercased and trimmed by the server
too, at most 128 characters) and `voice_type_rid` (the voice type FormID).
No migration: `voice_id` goes to the existing `core_npc.voiceid` column and
`voice_type_rid` to `core_npc.metadata` (`{"voice_type_rid": "00013AE6"}`).
Both follow the fill rule of the other fields: `Npc::fillMissingVoice()`
runs after every managed registration, new or repeated, and only sets empty
values. The metadata write is a read-modify-write under a row lock, so other
metadata keys are kept.

The dialogue API uses the stored `voice_id` as the TTS voice of the NPC's
replies. The player is not registered here; its voice is the
`player.voice_id` setting. A future utility will upload voice samples for
cloning (not implemented).

## Activation (2026-10-29)

How it was decided before: there was no activation. Every registered NPC
got `status: managed` and `managed_by: plugin` from
`NpcManagementPolicy::managerFor()`; nothing was stored, and only rejected
rids (`player_reference`, `plugin_mismatch`, unresolved references) were
left out.

`npc.add` now accepts the optional `npc.activation`: `auto` (default, the
policy decides) or `manual` (the player pressed the activation key; the
server activates the NPC even if the policy would not). Any other value is a
`400`. `npc.add.result` gains `npc.activation` (echo), `npc.active` (bool)
and `npc.activation_reason` (`policy`, `manual`, the policy's reason for
leaving it inactive, or the rejection reason). `managed_by` is unchanged
and independent of activation.

- `NpcManagementPolicy::inactiveReasonFor()` returns `null` (activate) for
  every NPC today; a future rule (for example creatures) returns its reason
  there.
- `NpcRegistrar::activate()`: `manual` calls `Npc::activate($id, 'manual')`;
  `auto` calls `Npc::activate($id, 'policy')` when the policy agrees, and
  otherwise only reads the stored activation. `Npc::activate()` never
  changes an NPC that is already active, so it keeps its first reason.
- Storage, no migration: `core_npc.metadata.active` (true) and
  `core_npc.metadata.activation_reason`, written by
  `NpcDAO::activate()` with the same row-locked read-modify-write as
  `voice_type_rid`. Inactive NPCs store nothing. Because the whole
  `core_npc` row is copied to `core_npc_history` at each save, a load
  restores the activation of that save (one timeline, see SaveState).
- Exception to decision 4 (fill only): `manual` turns a registered but
  inactive NPC active. Nothing ever deactivates an NPC; a later `auto`
  keeps it active.
- Rejected rids are never activated, even with `manual`.

The open decision above (`managed_by_source`) is still open; activation does
not need it.

## Runtime (FF) references (phase 2)

Status (2026-11-05): implemented, with these changes to the plan below
(decided with the user):

- **No playthrough scope and no separate table.** The database holds a single
  playthrough; a future playthrough manager will copy whole schemas. `FF`
  actors live in `core_npc_actor` with `plugin = ''` and the full rid as
  `refid`, and the foreign key from `plugin` to `core_game_files` was dropped.
  `playthrough_id` is not required (and is ignored) in `npc.add`, and
  `missing_playthrough_id` does not exist.
- **Reuse** moves the link to the new NPC and keeps the previous owner in
  `replaced_character_id` / `replaced_name`, for information. Since
  2026-11-06 a load from before the reuse no longer gives it back: links are
  runtime state, and the next `npc.add` for the rid corrects them (see
  `../SaveState/PLAN.md`, "Actor links are not save state").
- `template_rid` / `template_plugin` are stored in `template_plugin` /
  `template_formid`; a template no loaded plugin owns is not stored.
- `npc.add` resolves the pending context references to the registered rid
  (`ContextManager::resolvePendingReferencesTo()`).
- The game RPC (`actor.inventory.get`) reaches a runtime NPC by `rid`.

The text below is the original plan, kept for reference.

Requested by the DLL on 2026-10-28. Depends on `../SaveState/PLAN.md`
(`created_gamets`, the playthrough ID, and restoring on load).

### Why

`FF` FormIDs belong to forms created while the game runs, such as actors
spawned with PlaceAtMe (random encounters, summons, many quest and mod
NPCs). They have no owning plugin, only exist in one playthrough, and the
game reuses the ID of a deleted runtime form for the next one it creates.
Today `npc.add` rejects them with `unknown_plugin_prefix`.

### Request

```json
{
  "type": "npc.add",
  "gamets": 123456,
  "npc": {
    "rid": "FF000D21",
    "playthrough_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
    "base_rid": "0001B0F2",
    "template_rid": "0001B0F2",
    "template_plugin": "Skyrim.esm",
    "name": "Buck Rogers [Bandit]",
    "race": "NordRace",
    "gender": "male",
    "class": "Warrior"
  }
}
```

- `playthrough_id`: required when `rid` starts with `FF`, and must be a UUID.
  It is ignored for normal rids, so the DLL may always send it.
- `plugin`: omitted for `FF` rids.
- `template_rid` + `template_plugin`: the nearest base NPC record that comes
  from a plugin. Optional; when sent, they are cross-checked like `rid` and
  `plugin` (`plugin_mismatch` on disagreement). Stored for information.
- `gamets`: required for every `npc.add`, at the top level (SaveState).

### Identity

An `FF` NPC is identified by `(playthrough_id, rid)` among the links that
are not marked deleted.

**ID reuse is detected by name.** The mod uses RealNames Extended, so every
spawned NPC gets its own name ("Buck Rogers [Bandit]", not "Bandit"). When
`(playthrough_id, rid)` is already linked to an NPC whose stored name differs
from the request's name:

1. the old link is marked deleted (`deleted_gamets` = the request's
   `gamets`); its NPC and data stay;
2. a new NPC is created for the rid (`created: true`).

The name is only used to notice that the rid now belongs to another actor.
It never identifies an NPC, and NPCs are never looked up by name. Accepted
limits: two spawned NPCs of the same name reusing the same rid are treated as
one; an actor whose name changes in game (renamed follower, quest reveal) is
treated as a new NPC.

Reloads are handled by SaveState: runtime NPCs created after the loaded save
are deleted, and links deleted after it are restored.

### Data: `core_npc_runtime_actor`

A separate table, because `core_npc_actor` is keyed by `(plugin, refid)` with
a required plugin.

| Column | Notes |
|---|---|
| `id` | Generated key (one rid can have several links over time). |
| `character_id` | FK to `core_npc`, `ON DELETE CASCADE`. |
| `playthrough_id` | UUID. |
| `rid` | Full runtime FormID, `FFxxxxxx`. |
| `name`, `race`, `gender`, `actor_class` | As in `core_npc_actor`. |
| `template_plugin`, `template_formid` | Nearest plugin base record, when known. |
| `base_plugin`, `base_formid` | As in `core_npc_actor`; empty for `FF` bases. |
| `created_gamets` | When the link was created. |
| `deleted_gamets` | When the rid was reused by another actor; null while active. |

Unique partial index `(playthrough_id, rid) WHERE deleted_gamets IS NULL`:
one active link per rid. Concurrent registrations use the same
`INSERT … ON CONFLICT DO NOTHING` approach as plugin actors.

### Result

```json
{
  "type": "npc.add.result",
  "status": "managed",
  "reason": null,
  "npc": {
    "reference_type": "actor",
    "rid": "FF000D21",
    "playthrough_id": "3f2b8c1e-…",
    "plugin": null,
    "template_plugin": "skyrim.esm",
    "template_formid": "0001B0F2",
    "character_id": 57,
    "created": true,
    "managed_by": "plugin"
  }
}
```

`reference_type` stays `actor`; the `FF` prefix already tells it is a
runtime actor. New rejection reason: `missing_playthrough_id`.

### Other requests

Any request carrying an `FF` rid must carry `playthrough_id` too. Actor
resolution (`ReferenceResolver`) gains a lookup by `(playthrough_id, rid)` on
active runtime links, and the typed reference objects (`speaker`, `listener`)
accept a `playthrough_id` field. Normal rids and the manifest are unchanged.

### Implementation order (after SaveState)

1. Migration: `core_npc_runtime_actor`.
2. Request fields (`playthrough_id`, `template_rid`, `template_plugin`) and
   validation; `plugin` optional for `FF` rids.
3. Registration of `FF` actors, including name-based reuse detection.
4. Actor resolution for `FF` rids in `ReferenceResolver` and dialogue.
5. Tests and the DLL contract in `README.md`.

### Required tests

- a new `FF` actor creates an NPC; the same rid and name again is idempotent;
- the same rid with another name marks the old link deleted and creates a new NPC;
- missing or malformed `playthrough_id` on an `FF` rid is rejected;
- the same rid in two playthroughs gives two NPCs;
- template cross-check and `plugin_mismatch`;
- dialogue resolves an `FF` speaker by `(playthrough_id, rid)`;
- with SaveState: loading before a reuse restores the old link and removes
  the new NPC.

## Renames (2026-11-05)

Mods such as RealNames Extended rename generic NPCs after they load, so the
first `npc.add` could store a placeholder name ("Bandit"). The DLL now waits
for the name to settle before registering, and when a registered plugin NPC
still changes its name it repeats `npc.add` with `previous_name` (DLL change:
CHIM_4 PR #13).

- `previous_name` is optional text of up to 255 characters, like `name`.
- For a resolved plugin rid, `Npc::rename()` overwrites
  `core_npc.canonical_name` and the link's `core_npc_actor.name` in one
  transaction, under a row lock. The result keeps `created: false`; other
  fields keep the fill rule. A stored name that differs from
  `previous_name` is still replaced (the DLL is the source of truth) and
  logged as a warning.
- An unknown rid is a normal registration under `name`.
- `FF` rids ignore `previous_name`: another name still means a reused
  FormID. Telling a rename from a reuse (same `base_rid`?) is undecided.
- 2026-11-09: a plugin rid that arrives under another name is renamed even
  without `previous_name`, because a name mod can choose a new name on each load.
- No migration. Names in prompts are read from `core_npc` when the prompt is
  built, so nothing else needs regenerating. Past context events keep the
  names they were recorded with.

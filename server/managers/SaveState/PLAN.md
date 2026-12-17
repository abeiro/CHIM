# SaveState

## Objective

Keep the server's NPC data in step with the game the player is actually
playing. The server holds **one timeline** per playthrough:

- when the player saves, the server records the NPCs' state at that point;
- when the player loads an earlier save, NPCs are restored to how they were
  at that save, and everything that happened after it is discarded. It never
  happened. For example, after the player dies, the game reloads the last save
  and the events between that save and the death are removed.

NPC runtime history and save points of every playthrough stay in these
tables, keyed by `playthrough_id`. The live `core_npc` row is only the active
playthrough's runtime laid over the shared authored profile. A different
character does not need its own PostgreSQL schema for that runtime.

Restoring is automatic. Since 2026-12-02 a large rollback is not lost: what
it removes is kept as a timeline branch the player keeps or deletes (see
"Timeline branches" below).

## Signals from the DLL

The DLL creates a `playthrough_id` (UUID) when a new game starts and keeps it
in the SKSE co-save, so every save of that character carries it.

### Save

`POST /api/v1/save/created`

```json
{ "type": "save.created", "playthrough_id": "3f2b8c1e-…", "gamets": 123456 }
```

Sent when the player saves (manual, quick, or auto save).

### Load

`POST /api/v1/save/loaded`

```json
{ "type": "save.loaded", "playthrough_id": "3f2b8c1e-…", "gamets": 120000 }
```

Sent after a save finishes loading, with the `gamets` stored in that save.

Both answer `200` when done and `400` for malformed input. They do their work
before answering, so the DLL knows the state is ready. Save must stay fast;
see "Copying".

Within one timeline `gamets` only grows, and anything after a loaded point is
discarded, so `gamets` alone identifies a point in the timeline. No save file
name or save ID is needed.

## Data

### `core_playthrough`

One row per playthrough seen: `playthrough_id` (UUID, key), `active`
(boolean, exactly one active), `last_saved_gamets`, `last_loaded_gamets`,
`created_at`, `updated_at`, and the player background: `player_background`,
`background_revision`, `background_updated_at` (see "Player background").
`relationship_retained_token` (nullable) points at the playthrough's latest
learned relationship checkpoint (see "Retained relationship checkpoint").

### `gamets` on NPC data

Every NPC row records when it appeared in the timeline:

- `core_npc.created_gamets BIGINT NULL`. It is set by `npc.add`, which
  therefore needs a `gamets` field (see "Changes to NpcRegistration"). Rows
  without it count as having always existed and are never removed by a load.
- Runtime actor links (`core_npc_runtime_actor`, see
  `../NpcRegistration/PLAN.md`) record `created_gamets` and `deleted_gamets`.

Plugin actor links (`core_npc_actor`) need no gamets: they are removed with
their NPC through the existing `ON DELETE CASCADE`.

### `core_npc_runtime_history`

The NPCs' past states:

| Column | Notes |
|---|---|
| `playthrough_id` | The playthrough this copy belongs to. FK to `core_playthrough`, `ON DELETE CASCADE`. |
| `character_id` | NPC. FK to `core_npc`, `ON DELETE CASCADE`. |
| `saved_gamets` | The save point this state belongs to. |
| `state_hash` | Hash of `state`, to skip unchanged NPCs. |
| `state` | The NPC's runtime as `jsonb`: `created_gamets`, `gamets_last_updated`, `metadata.active`, `metadata.activation_reason`, the generated `extended_data` documents (`middle_term_memory`, `dynamic_biography`, `state`, `inventory`, `factions`) and `plugins_data`. |

Primary key `(playthrough_id, character_id, saved_gamets)`. The same NPC can
have a copy at the same game time in two playthroughs. Authored profile
columns, `metadata.settings`, `metadata.voice_type_rid` and any other
`extended_data` key are not in the copy. `core_npc_actor` is not copied.
`core_npc_runtime` holds the same document for a playthrough that is not the
one currently projected onto `core_npc`. The original `core_npc_history`
is retained for upgrade compatibility and is no longer written by game saves.

### `core_save_point`

Every save signal received: `playthrough_id`, `gamets` (key on both),
`created_at`. A save where no NPC changed adds no history row, so this
table is what counts the saves for retention and lets a load be checked
against a known save point.

## Copying (save.created)

In one transaction:

1. Check the playthrough (see "Playthrough check").
2. Insert one history row per NPC whose state changed since its latest
   history row, or that has none yet. This is a single
   `INSERT … SELECT … WHERE md5(to_jsonb(n)::text) IS DISTINCT FROM <latest hash>`
   that runs entirely in PostgreSQL, so the data never passes through PHP.
   Unchanged NPCs add nothing. A second save at the same `gamets` replaces the
   rows of that point.
3. Record the save point and update `last_saved_gamets`.
4. Apply retention (below).

## Retention

Only the last **N** save points are kept. N is the setting
`npc_history_saves` in `config/config.inc.php`, default 50, to be tuned by
watching how the database grows.

Pruning cannot simply delete history rows older than the N-th save. An NPC
that has not changed for a long time has its only history row at an old save,
and that row is still its state at every newer save. So, with `S` the oldest
kept save point:

- delete save points older than `S`;
- for each NPC, keep its latest history row at or before `S`, and delete its
  older rows;
- keep every row after `S`.

This runs at the end of `save.created` as two indexed `DELETE` statements.

Loading a save older than `S` cannot be restored exactly. NPCs are restored to
the oldest state available, NPCs created after the loaded point are still
deleted, and a warning is logged.

## Restoring (save.loaded at gamets T)

In one transaction:

1. Check the playthrough.
2. Delete the NPCs created after the save point
   (`created_gamets > T`). Their actor links and history go with them through
   `ON DELETE CASCADE`. If the player meets that actor again, `npc.add`
   registers it as new.
3. Restore every remaining NPC to its latest history row with
   `saved_gamets <= T`, using `jsonb_populate_record`. Only rows whose current
   state differs are updated. An NPC with no history row at or before T keeps
   its current state, which only happens for data from before this feature.
4. Runtime actor links: delete those created after T, and restore those
   marked deleted after T (`deleted_gamets > T` → `NULL`).
5. Delete history rows and save points with `gamets > T`. That future is gone.
6. Update `last_loaded_gamets`.
7. Cancel pending dialogue: every active message in the `player` scope
   (`/dialogue/request`) and the `user_input` scope (`/user/input`) is
   cancelled through `MessageHandler`, and its `core_dialogue_request` is
   marked cancelled. A dialogue still generating fails when it tries to
   complete its cancelled message, and is already marked cancelled. This
   step runs after the database transaction, because messages are not part
   of the restored data.

Loading the most recent save restores the state of that save, which also
drops changes made after it that were never saved.

## Playthrough check

- First signal ever: its `playthrough_id` becomes the active playthrough.
- Same as the active one: proceed.
- A different `playthrough_id`: the player started a new game or loaded
  another character. The previous playthrough's history and save points stay.
  Its live runtime is parked in `core_npc_runtime`. A save of the playthrough
  being entered projects that park (or an empty runtime, the first time). A
  load restores that playthrough's history at the loaded time. Authored NPC
  data and global settings stay on the shared rows. The actor map is not
  swapped.

## Not covered yet

Long-term memories (`core_memory`) record the `gamets` they belong to and
are deleted after T on load, and after the point of a save, together with the
context events. The Recollections (internally middle-term) summary lives in `core_npc.extended_data`, so it
is copied and restored with that playthrough's runtime. Switching away parks
it and switching back returns the copy for the playthrough now active. See
`../../workers/README.md`. Other memory sources, when added, must record
their `gamets` the same way: deleted after T, never copied. They are append-only, so they need
no history table. Context events (`core_context_event`) already do this: a
load deletes the active playthrough's events after T and cancels its pending
dialogue lines, and a save deletes events after its point, like history.

Other requests being processed during a load, such as an `npc.add`, may
write after the restore. That is accepted for now: the DLL drops their
results by `session_id`.

The future playthrough manager, which would archive an inactive playthrough
once the player confirms it, is not implemented. Until it exists the player
background (`core_playthrough.player_background`) and
`core_relationship_config.playthrough_id` stay authored data keyed by
playthrough, kept as they are; see "Player background".

## Changes to NpcRegistration

- `npc.add` gains a required top-level `gamets` (non-negative integer), as in
  `dialogue.request`, stored as `core_npc.created_gamets` for new NPCs.
- Runtime (FF) NPCs use `created_gamets` / `deleted_gamets`; see
  `../NpcRegistration/PLAN.md`, "Runtime (FF) references".

## Code layout

- `managers/SaveState/SaveStateManager.php`: `recordSave(playthroughId, gamets)`
  and `restoreLoad(playthroughId, gamets)`; the playthrough check, retention,
  and cancelling dialogue after a load.
- `managers/MessageHandler/MessageHandler.php`: `cancelScope(scope)`, which cancels
  every active message in a scope (the queue already supports cancelling by
  scope and age).
- `core/entities/system/Playthrough.php` + `AbstractPlaythrough` + `PlaythroughDAO`.
- `core/entities/system/NpcHistory.php` + DAO: the copy and restore
  statements, written in SQL for speed.
- `api/v1/save/created.php`, `api/v1/save/loaded.php` and their routes.

## Implementation order

1. Migration: `core_playthrough`, `core_save_point`, `core_npc_history`,
   `core_npc.created_gamets`. Setting `npc_history_saves` in the config
   template.
2. `gamets` in `npc.add`.
3. DAOs and `SaveStateManager` (copy, restore, playthrough check).
4. Endpoints and routes.
5. Tests, then a manual test from the game: save, change an NPC, load.
6. DLL contract in `README.md`.

## Required tests

- first save copies every NPC; a second save without changes adds nothing;
  a changed NPC adds one row;
- loading restores changed NPCs to the save's state;
- loading deletes NPCs created after the save point, with their actor links;
- NPCs without `created_gamets` are never deleted;
- history after the loaded point is deleted; saving again afterwards works;
- loading the latest save drops unsaved changes;
- loading at a point before any history leaves NPCs unchanged;
- playthrough check: first ID becomes active; a new ID keeps the previous
  history, parks its runtime and starts empty; returning loads that
  playthrough's own runtime;
- restoring uses the runtime document; an authored column changed after the
  save is kept, and a legacy full-row copy applies only its runtime keys;
- retention keeps the last N save points; an NPC unchanged since before the
  oldest kept save still restores correctly at every kept save;
- loading a save older than the kept ones restores the oldest state and logs
  a warning;
- loading cancels active `player` and `user_input` messages and their
  dialogue requests, and
  leaves other scopes, such as `npc`, untouched;
- malformed signals return 400.

## Decisions taken

1. History is kept for the last N save points, N configurable
   (`npc_history_saves`, default 50).
2. Loading a save cancels pending dialogue messages, which belong to the
   discarded future.

## Implementation status (2026-10-28)

Done, with tests against PostgreSQL in a temporary schema
(`tests/SaveState`). Migration `Version20261028150000` is applied. DLL
contract: `README.md`. Pending: the manual test from the game.

Deviations from the layout above:

- All the timeline SQL lives in one DAO, `PlaythroughDAO`, exposed through
  `Playthrough`, because save and load each touch several tables in one
  transaction. `core_npc_history` and `core_save_point` are mapped as
  `AbstractNpcHistory` / `AbstractSavePoint` only so the test schema can be
  created; they have no system classes.
- Switching playthrough also clears `core_npc.created_gamets`, so the new
  timeline starts from the current NPCs and a later load cannot delete NPCs
  of the previous playthrough by their old in-game times.
- A save at or before existing history replaces it: that history belongs to
  a future discarded without the load signal reaching the server.

## Saves and loads without fences (2026-11-06)

Contract for the DLL: `README.md`, "Session ID". This replaces the guarded
saves and loads of 2026-11-05 (migration `Version20261105160000`), which
kept load fences and receipts on the server (abeiro/chevo issue #38).

- `core_timeline_control` has exactly one row, seeded by the migration. Every
  save and load locks it first (`FOR UPDATE`), so they are ordered even before
  any playthrough exists. A missing row is a schema error; the server never
  creates it again at zero. The active playthrough is still read from
  `core_playthrough`.
- `control_revision` grows with every save and load. It is internal: the
  memory workers capture it with the active playthrough
  (`Playthrough::captureWorkerControl()`) and publish only while both are
  unchanged (`Playthrough::withCurrentWorkerCapture()`), so a result computed
  before a save, load or switch is skipped.
- Each signal is applied as it arrives; there is no receipt, retry answer,
  ordering check or readiness. A load is per DLL load, so the DLL makes a
  new `session_id` for each one and drops results that echo another; the
  server only logs it for saves and loads. A session is not a playthrough:
  loading the same save twice gives two sessions of one playthrough.
- Pending dialogue (`cancelScope`, `DialogueRequest::cancelPending`) is
  cancelled inside the load's transaction, on the shared connection, so a
  failure rolls back the restore, the cancellation and the revision together.
- Plugins are told after the commit. A crash between commit and
  notification loses it. There is no outbox.
- `Playthrough::withActivePlaythrough()` runs a bounded database change only
  while a given playthrough is the active one, holding that row shared so a
  save or load waits for it; another playthrough is refused with
  `inactive_playthrough` and is never replaced by the active one. Dialogue
  admission uses it.
- Removed with the paired DLL: `GET /api/v1/save/state`,
  `GET /api/v1/npc/receipt`, guarded `npc.add`, `withCurrentFence()` and the
  receipt code. The fields of the guarded protocol are refused with `400`.
- The tables and columns of the guarded protocol (`core_save_operation`,
  `core_registration_operation`, `core_actor_binding`,
  `core_actor_assignment`, the fence columns of `core_timeline_control` and
  `core_npc_actor.assignment_*`) stay in upgraded databases, rows included,
  and are no longer read, written or mapped; a fresh schema built from the
  mappings does not have them. The later archive migration moves them;
  earlier migrations are not edited.
- Known limits: these tests run against PostgreSQL only;
  `tests/SaveState/Support/PostgresTestSchema.php` builds tables from the
  mappings, so test suites that save or load must seed the control row.

## Player background (2026-11-05)

Migration `Version20261105200000` adds three columns to `core_playthrough`:
`player_background TEXT NOT NULL DEFAULT ''` (at most 4000 characters,
checked with `char_length`, so the database must use UTF8),
`background_revision BIGINT NOT NULL DEFAULT 0` and
`background_updated_at TIMESTAMP(0) NULL`, with a check that the revision
is 0 or more. Running it again changes nothing: columns and checks that
already exist are skipped. The background is not a persona and not an NPC:
there is no persona or history table.

- It sorts after `Version20261105160000` and before `Version20261105210000`.
  A database that already ran `210000` runs it afterwards, out of order;
  Doctrine allows that, and it only alters `core_playthrough`. Its `down()`
  refuses to run, because dropping the columns would delete what players
  wrote.
- Saves, loads and switches never write these columns, so a background
  survives loading an older save and switching back, and a new
  `playthrough_id` starts blank (`''`, revision 0, no time). The mapping
  declares the same defaults, because `activate()` inserts a new playthrough
  without naming the columns.
- `Playthrough::readBackground($id)` returns the background of exactly that
  playthrough, active or not, or null when it is unknown. It never falls back
  to the active playthrough.
- `Playthrough::updateBackground($id, $text, $expectedRevision)` checks its
  input before any database work, without conversion, and throws
  `InvalidArgumentException` otherwise: the ID is a canonical lowercase UUID
  (not trimmed or lowercased), the text a string of valid UTF-8 without NUL
  and at most 4000 characters, kept byte for byte, the revision an `int`
  of 0 or more. The checks are in `PlaythroughDAO`, so calling the DAO
  directly does not skip them.
- In one transaction it locks only that playthrough row
  (`FOR NO KEY UPDATE`, so a save point or other row that references the
  playthrough can still be inserted; a save of that playthrough waits for the
  edit, because it updates the row) and decides, in this order: unknown ID →
  `rejected`/`not_found`, nothing created; another revision →
  `rejected`/`stale_revision` with the current background, even for the same
  text; the same text → `accepted`, `changed: false`, nothing written, the
  revision and time unchanged; otherwise the text is stored, the revision
  grows by one and the time is set: `accepted`, `changed: true`. At the
  largest BIGINT revision a change is `rejected`/`revision_exhausted` instead
  of failing in SQL. Only the three background columns are written; `active`,
  `updated_at`, `last_*_gamets` and the control row stay as they are.
- It never locks `core_timeline_control`, so it cannot deadlock with a save
  or load, which lock the control row first and then playthrough rows. A
  later change that needs both must lock the control row first, and never
  the control row after the playthrough row.

- The editor (2026-11-05) reads and writes it only at
  `/api/v1/edit/playthrough/{playthrough_id}/background`, through
  `Playthrough::readBackground()` and `Playthrough::updateBackground()` with
  the revision it read. The generic edit API keeps `playthrough` read-only.

Done (2026-11-06): dialogue reads the background of the `playthrough_id`
validated and frozen before the request is answered with `202`, and checked
against the active playthrough there (`409 inactive_playthrough`
otherwise). The context is built for that ID; the active playthrough is not
looked up again later.

Still to do, by the future playthrough manager: the background, and
`core_relationship_config.playthrough_id`, are authored data kept per
playthrough. Whether they stay keyed by playthrough once that manager can
archive inactive playthroughs is not decided; they are kept as they are,
and this cleanup does not implement that manager.

## Actor links are not save state (2026-11-06)

`core_npc` is the only canonical entity; the link from a game actor to an NPC
(`core_npc_actor`) is runtime state that `npc.add` sets, and a refid, above
all a runtime (`FF`) one, is not guaranteed to name the same actor after a
load. So saves and loads no longer touch the actor map
(abeiro/chevo issue #36):

- A save no longer copies `core_npc_actor` rows to `core_npc_actor_history`,
  and a load no longer puts them back, deletes links from that history or
  appends `restore` absent assignments. This holds for save points marked
  `identity_snapshot_version = 1` and for legacy (unmarked) ones alike.
- The legacy rule that gave a reused `FF` rid back to the NPC in
  `replaced_character_id` on load is removed. `replaced_character_id` /
  `replaced_name` are still written by `npc.add` on reuse, for information.
- After a load the links stay as they are, including renames
  (`previous_name`) and relinks made after the save, and `npc.add` corrects
  them when the actors appear. NPC state still comes back from
  `core_npc_history`.
- Assignments (`core_actor_assignment`) and bindings are no longer written
  (2026-11-06, see "Saves and loads without fences"): registration, the
  editor, saves, loads and switches leave them alone, and the actor-map lock
  is gone. Every actor writer takes only its key's advisory lock.
- `identity_snapshot_version` is no longer written (new save points leave it
  null) and nothing reads it; see the next section.

Done by the archive migration `Version20261106120000` (2026-11-06):

- `core_npc_actor_history`, `core_actor_assignment`, `core_actor_binding`
  and `core_registration_operation` moved, rows included, to schema
  `chim_retired_20261106`; `core_npc_actor.assignment_*` and
  `core_save_point.identity_snapshot_version` values are archived there and
  the columns dropped. `Version20261105170000::down()` stays irreversible
  and unedited.
- The mappings `AbstractNpcActorHistory` and
  `AbstractSavePoint.identity_snapshot_version` are removed, so the schema
  built from the mappings matches the migrated one. Upgrade steps are in
  the root README.

## Narrator and player history retired (2026-11-06)

The B2 batch (see `managers/ContextManager/PLAN.md`, "Retired batches")
added narrators (`core_persona`) and a per-playthrough player character
(`core_playthrough.player_character_id`, `player_context_revision`), with
their save history in `core_persona_history` and
`core_player_membership_history`. Nothing ever created a persona or assigned
the player's character: no route, editor page or worker called
`PersonaDAO` or `Playthrough::assignPlayerCharacter*()`, so saves copied and
loads restored empty tables. Only the dormant protocol-2 capture and
conversation code, which nothing reaches, read them.

The code is gone: `PersonaDAO`, `Persona`, `Playthrough::assignPlayerCharacter()`,
`assignPlayerCharacterAtFence()` and `resolvePlayerSubject()`,
`Npc::createCharacterWithoutActor()`, the history copy, restore, prune and
switch-time deletes in `PlaythroughDAO`, and the mappings
`AbstractPersona`, `AbstractPersonaHistory`,
`AbstractPlayerMembershipHistory` and the two `AbstractPlaythrough` fields.
The player stays `{player: true}` in context events, as before B2.

With that history gone, the save point B2 inserted at a playthrough's first
load or switch (its baseline) is not written either. A load before the first
save of a playthrough is again logged as older than every kept save; nothing
else reads `known_point`.

The tables and columns stay in the database, rows included, and are not
read or written. The later archive migration moves or drops them; earlier
migrations are not edited.

## Retained relationship checkpoint (2026-11-25)

`relationships.never_clear_data` (global, off by default) follows the donor's
"Never Clear Relationship Data" for the learned relationship checkpoint only;
NPC restore, deletion, context events and memories keep their load rules.
Migration `Version20261125090000` adds
`core_playthrough.relationship_retained_token`, and the grant's negotiated
`retention_requested` and `retained_token` on `core_relationship_session`. It
seeds the pointer from the current native session's applied token when that
is a stored checkpoint of the same playthrough, never from an offered token.

The pointer is written in the load transaction (under the control and
playthrough row locks) and in offer promotion (under the dialogue lock of the
active playthrough row and the grant lock). The grant's result is fixed when
it is created, so a repeated session answers as first decided. The wire
contract is in `README.md`, "Relationship checkpoint and retention".

## NPC task progress (2026-11-26)

NPC persistent tasks (`core/entities/NPC_TASKS.md`) split into an authored
definition (`core_npc_task`), which saves, loads and switches never touch,
and explicit completions (`core_npc_task_progress`), which are save state.
Migration `Version20261126100000` adds `core_npc_task_save_mark`, one row per
save of a playthrough, keyed by `(playthrough_id, gamets)` with a foreign key
to `core_playthrough` only. It deliberately has no foreign key to
`core_save_point`: `activate()` empties that table on every switch, and a
task completion must still be rewound when the player switches away and
back to an earlier save. `PlaythroughDAO` maintains the marks itself, only
for the playthrough being saved or loaded:

- `saveRows()` calls `markTaskProgress()`: it drops the playthrough's marks
  at or after the save's `gamets`, records the highest completion number as
  the new mark, and keeps the playthrough's newest `keptSaves` marks.
  Completions are written under the shared control lock, so none can commit
  while the save holds it. A save that switches playthrough (no load seen),
  or a save of the same playthrough before one of its retained marks (a
  missed load: game time only goes back through one), first rewinds as a
  load at its `gamets` would; this is a bound, not the state of the unknown
  loaded save. A missed load followed by a save at the same `gamets` as a
  retained mark, or later than all of them, cannot be seen and is not
  rewound. Nothing else in `saveRows()` changed.
- `restoreRows()` calls `rewindTaskProgress()` on **every** load, switching
  or not: it deletes the completions above the exact mark of the loaded
  point (else the newest earlier retained mark, else all of them) and the
  marks after the point. This rewinds a completion made after a save at the
  same `gamets`. Two saves at the same `gamets` still share one mark, the
  later one; see "Limits of the boundary" there.

Nothing else in a switch changes: NPC history and save points are still
discarded, NPCs are not restored, and there is no co-save pairing. The save
and load answers are unchanged.

## Action receipts are not save state (2026-11-27)

A terminal `dialogue.action` report (`core_action_receipt`, contract in
`api/v1/dialogue/PLAN.md`, "Action receipts") is keyed by the queue message
it reports. Saves, loads and switches do not copy, rewind or delete these
rows. Message retention deletes a finished queue row and the database deletes
its receipt with that row. A report whose session is no longer the active
playthrough's current load is refused; the load protocol itself is unchanged.

## Dynamic profile copies and requests (2026-11-28)

The dynamic profile (`workers/README.md`, `dynamic-biography`) keeps evolved
profile fields and recent developments in `extended_data.dynamic_biography`.
That key is already a runtime key, so `core_npc_runtime_history` saves and
restores it per playthrough like `middle_term_memory`; the authored columns,
which saves and loads never rewind and every playthrough shares, are never
written by it. `core_npc_history` is not involved.

Two tables of its own follow the timeline (migration `Version20261128150000`):

- `core_npc_dynamic_profile_history (copy_id, playthrough_id, character_id,
  updated_gamets, state_hash, state, created_at)` holds the document each
  update replaced, for "Revert last update"; the worker keeps the newest 10
  per NPC and playthrough. A save or load at T deletes that playthrough's
  copies with `updated_gamets > T` (`PlaythroughDAO::discardDynamicProfileCopiesAfter()`),
  so a copy never points to a discarded future. Other playthroughs' copies stay.
- `core_npc_biography_request (character_id, playthrough_id, requested_at)`
  holds "Update profile now" requests. A load and a playthrough switch delete
  every request (`discardDynamicProfileRequests()`): a request is never carried
  to another moment.

Deleting a playthrough or an NPC removes both by cascade. The server-made NPC
runtime copy of a playthrough (`captureNpcRuntime()`/`restoreNpcRuntime()`)
does not include the dynamic profile copies.

## Timeline branches (2026-12-02)

Decision: a rollback of at least `timeline.rollback_prompt_days` in-game days
(global, default 1, 0 turns it off) still rewinds the live tables at once, but
every row it removes is moved into an archive instead of being dropped. The
player then keeps or deletes that archive. Rollbacks under the threshold, such
as reloading after a death, cut exactly as before.

Why an archive and not "leave the later rows live": reads cut at the request's
`gamets`, "now" is `MAX(gamets)` in several places, the next save would treat
the rows as a missed load, and the game's co-save has already gone back to the
save. With the archive the live tables after Keep and after Delete are the
same, so prompts, memories, guards and the co-save stay consistent, and
nothing waits for the player's answer.

- **Detection** (`PlaythroughDAO::openBranch()`): from the point T to the
  newest context event or memory of that playthrough after T. No rows after T
  or a shorter span: plain cut. A playthrough switch alone never archives;
  only the loaded playthrough's own span counts.
- **Both cut paths.** `restoreRows()` (cause `load`) and `saveRows()` for a
  save earlier than recorded rows (cause `save`, a missed load).
- **Capture.** Migration `Version20261202090000` adds an `AFTER DELETE`
  statement trigger on each timeline table that copies the statement's
  deleted rows into `core_timeline_branch_row` in one insert, only while the
  transaction's `chim.timeline_branch` setting names a branch, which
  `openBranch()` sets and `closeBranch()` clears around the cut. Cascaded
  children (diaries, private thoughts, physical observations, encounter
  transitions and receipts, letter receipts) are captured the same way.
  Retention, editors and restores are unaffected; save-mark retention that
  runs inside the cut uses `withoutArchive()`. Not archived: Background Life
  position samples, encounter participants, holds and loot (rebuilt from
  transitions and receipts, and rewritten for surviving encounters during
  the cut), schedule outcomes and dialogue queue rows. Greeting rows after the
  point, leased ones included, are archived with the rest.
- **Answer.** The `save/loaded` (and `save/created`) answer carries
  `rollback: {branch_id, status, from_gamets, to_gamets, days, events,
  memories, decision_path}`. The game asks the player and posts
  `save/rollback-decision`. The web page Control Panel › Playthrough
  Management › Other timelines lists every branch and answers it too.
- **Keep / Delete.** Keep marks the branch `kept`; Delete purges its rows and
  marks it `discarded`. An unanswered branch stays `pending`, which behaves as
  Keep. Each playthrough keeps its newest `timeline.kept_branches` pending
  branches (default 10). A branch the player chose to keep is never purged
  (2026-12-16); deleted branches do not count, and only their newest 20
  records are kept.
- **Plugins.** `SaveEvent::$timelineBranchId` names the branch; plugin
  tables are not archived.
- **Not yet:** restoring a kept branch into the live timeline, and letting
  NPCs recall a kept branch as "another timeline".
- **Editor deletes (2026-12-03).** Deleting records on the Events page or the
  in-game Chat page reuses the same archive with cause `edit`
  (`Version20261204090000`, `EditArchiveDAO`). Edit branches start `kept`,
  become `restored` after Undo, may span a single game time, and are left out
  of the Other timelines list, the kept-branch limit and keep/delete answers.
  Their restore (`EditArchiveDAO::restore()`) is the first live-timeline
  restore; it refuses a branch a later load rewound past.

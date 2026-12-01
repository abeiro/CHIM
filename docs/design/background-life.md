# Background Life (game side)

Background Life (BGL) lets chosen NPCs live their own day while the player is
elsewhere. The server decides and stores; the plugin keeps a copy of the
roster, watches the roster NPCs' AI packages and reads positions. The full plan
is `managers/BglManager/PLAN.md` in the chevo repository, and the server API is
in `managers/BglManager/README.md` there. This is phase 1: observing only.

## Roster

- `BglRoster` keeps the roster as a set of actor FormIDs. The set is replaced as
  a whole and read without a lock, because package events can come from any
  thread.
- The co-save record `BGLR` (version 1) holds the FormIDs. It is
  published as soon as the save loads, so the package watcher filters from the
  first frame, before the server answers. SKSE's `ResolveFormID` fixes the IDs
  after a load order change.
- When a session becomes ready (`SaveState` ready handler), and when the server
  socket reconnects, the plugin posts `bgl.roster` to `/api/v1/bgl/roster` with
  the copy as `{plugin, refid}` pairs (the plugin is empty for runtime `FF`
  actors, whose refid is the full rid).
- The request is queued after `save/loaded`. The server restores its NPC rows
  before it answers that call, so no fixed wait is needed (the old system
  waited about 15 seconds). A `409 restoring` is asked again after 3 seconds,
  at most 5 times in all. A newer load withdraws the request.
- The server's list wins: its actors are looked up in the current load order
  and replace the set. Actors whose plugin is not loaded are counted and
  skipped.

## Package watcher

`TESPackageEvent` fires constantly. `GameEvents` passes only the plain IDs to
`BglRoster::onPackageEvent`, which:

1. returns at once unless the actor is on the roster (one atomic load and one
   hash lookup); events of roster NPCs are logged as `bgl_package_event`;
2. ignores package ends, because the next package's start follows;
3. during a wait or sleep, only counts the change;
4. otherwise reports a new package, and a change (type 1) of the same package, at most
   once per 10 real seconds per NPC. A change is a package state change, not an arrival
   marker: in game (2026-11-30) Orianne's CHIM travel package changed once 6 minutes into
   a trip and once 3 seconds after another trip started. The server decides arrivals from
   the reported positions.
   The position is read on the game thread and posted to
   `/api/v1/bgl/positions` with `source = package`.

The layout of `TESPackageEvent` is defined in `skyrim/MissingEvents.h`. It
follows powerof3's CommonLibSSE and has not been checked in game yet.

## Waits and sleeps

Most package trouble in the old system came from waits. When a wait or sleep
starts, package reports stop and only the log keeps them. When it ends, the log
says how many changes happened (`bgl_time_skip_ended`), the debounce starts
over, and every roster NPC is read once and posted with `source = request`.

## Positions

`ActorPosition::read` returns the raw sample the server expects:

- `rid`, `gamets`, `loaded`, `interior`;
- `worldspace_rid` (null indoors), `cell_rid`, `location_rid`;
- `x`, `y`, `z`;
- `package` with its `rid`, the `procedure` name (for example `Sandbox` or
  `Sleep`) and its `editor_id` (null unless a plugin such as po3 Tweaks keeps editor
  IDs in memory). A package built from a Creation Kit template reports `Package` as its
  own type; the procedure is then read from its procedure tree (its own, else its
  template's), each step named by its class without the `BGSProcedure` prefix (`Travel`,
  `Sandbox`, `Sleep`, `Eat`...). Most templates first travel to their place and then do
  the real activity, so the procedure is the last step that is not `Travel`; a tree of
  Travel only is `Travel`, and one that names no step is `Package`.

The cell is the live parent cell, or else the cell the save keeps for an
unloaded persistent actor. Nothing is resolved in the plugin; the server turns
the sample into a place.

## Game call `bgl.position.get`

The server's `bgl-track` worker calls this for NPCs whose newest position is
too old.

- **Params:** `{"actors": [...]}` with 1 to 20 entries, each `{plugin, refid}`
  or `{rid}`.
- **Answer:** `{"samples": [...], "missing": [index, ...]}`, where `missing`
  lists the actors not found in this game.
- **Errors:** a malformed list answers `bad_params`.

## Background Life page

`BackgroundLifeView` (`Data/PrismaUI/views/CHIM4/background_life.*`) is the
in-game page. The CHIM menu and CHIM Actions open it; **Open on server** closes it
and opens the server's own page in the Server browser. It has three tabs:

- **Roster**: each NPC with its modes (schedule, control, relation), its state
  (Travelling, Kept by Background Life or Own routine, with what it is doing),
  where and when it was last seen, where the game says it is now, and its last
  run. **Enrol** adds the NPC under the crosshair when the page opened, and
  **Remove** (confirmed in the row) takes one off; both write `enabled` through
  `POST /api/v1/bgl/npc-rules`, then ask for the roster again
  (`BglRoster::synchronize`) so the package watcher follows. **Run now** is shown
  but disabled: the server's Run now route only answers its own web page.
- **Map**: a placeholder until the map renderer lands.
- **History**: a link to the server's History page until the journal has a
  game-facing read.

The page never calls the server. Native code reads the roster with
`POST /api/v1/bgl/game-roster` (`{"type": "bgl.game.roster", "playthrough_id",
"session_id"}`), which the server answers only for the load it follows. On the
game thread it then finds each NPC's actor from its `{plugin, refid}` and reads
where it is: outdoors its own worldspace and x/y; indoors the outside end of a
door out of its cell, else the map marker of its location (or a parent location).
Unloaded persistent actors keep the cell and position the save holds. An NPC the
game can't place keeps the server's newest map position. Tamriel and the
worldspaces inside it (the walled cities) share Tamriel's coordinates; any other
worldspace is named instead. Every answer is fenced by the load session, the
opening and the request number, and closing the page releases its focus.

## Log lines

`bgl_roster_loaded`, `bgl_roster_synchronized`, `bgl_roster_applied`,
`bgl_roster_retry`, `bgl_roster_failed`, `bgl_position_read`,
`bgl_positions_refused`, `bgl_positions_failed`, `bgl_time_skip_started`,
`bgl_package_sink_alive` (first package event of any actor), `bgl_package_event`
(every event of a roster NPC),
`bgl_time_skip_ended` and `bgl_roster_applied` (with package event counters),
`bgl_package_debounced`. RPC reads also write `bgl_position_read source=rpc`.

## Not yet

- Roster changes made in the server UI reach the game on the next load or
  reconnection. A push message comes with phase 2.
- Package targets (`target_rid`) are not read yet.

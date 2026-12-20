# LocationManager plan

Status (2026-11-09): phases 1 and 3 are implemented on the server; the DLL
export (phase 2) is written in CHIM_4 (`features/locations/LocationExport`,
branch `claude/project-thread-78nmvl`, not tested in game yet). The contract as implemented is in
[`README.md`](./README.md).

Status (2026-11-20): phases 4, 6 and 7 are implemented on the server and in
CHIM_4 (`features/locations/NamedPlaces`, not tested in game yet): named places
of kind `curated` and `player`, and the vicinity of a position in the dialogue
scene. Phase 5 is not started.

Status (2026-12-01): phase 5 is implemented on the server: the Locations page
lists game and custom locations together, creates, edits, promotes and
deletes custom locations, and keeps overrides of game locations in
`core_location_custom`. The game exports again on its own when the server's
`locations/sync-status` says the catalog is empty or the load order changed
(CHIM_4, not tested in game yet). Interior custom locations and JSON import
and export are not built.

Deviations of phases 4, 6 and 7: one route, `POST /api/v1/locations/place`,
serves both kinds and the rename and remove, instead of `locations/curated`;
no anchor reference is sent or stored (the coordinates are kept as `manual`);
places exist outdoors only; the position travels in `dialogue.request`
(`location.position`) and the vicinity goes into the scene description, not
yet into `location` context events; `at` is added to the relations for a
position inside a named place.

Deviations from this plan: `core_location_custom` is not created yet (it comes
with the edit API, phase 5); positions are recomputed over the whole catalog
after every batch instead of only on `final`, so `final` is only logged.

## Objective

Give the server a stable catalog of Skyrim locations, so that:

- a `location` context event gets a stable `location_id` (the column already
  exists in `core_context_event`, and `LocationEventNormalizer` leaves it
  empty until this manager exists);
- each location has a position on a global map (worldspace coordinates), so
  NPCs and the player can later be placed on that map;
- when the player leaves every location (a location change to nothing), the
  server can say the player is "near X" or "in the surroundings of X" from
  coordinates;
- the catalog is built from scratch by the DLL export in the Utilities window;
  nothing is imported from the legacy table, which is described below only as
  reference;
- the catalog survives load-order changes (no runtime FormID is ever an
  identity);
- curated rows (what `chim_added` was in the legacy table) and, later,
  locations created by the player live in the same table without being forced to be unique per
  game FormID.

The ContextManager keeps not resolving locations itself (see
`../ContextManager/PLAN.md`). The ReferenceResolver gets its missing
`location` strategy (step 8 of `../ReferenceResolver/PLAN.md`).

## What the previous plugin did

Reference: `Dwemer-Dynamics/CHIM`, branch `unstable`, `Plugin/Papyrus.cpp`.

### Location marker lookups

`getLocationCenterMarkerImpl(location, modifier)` walks
`BGSLocation::specialRefs` and returns the first reference whose
`BGSLocationRefType` matches the modifier. All five types are in
`Skyrim.esm`, so their FormIDs are the same in every load order:

| Modifier | `BGSLocationRefType` | FormID |
|---|---|---|
| 0 | LocationCenterMarker | `0001BDF1` |
| 1 | InsideEntranceMarker (`insideMarkerRefType`) | `000130FC` |
| 2 | BossTreasureMarker | `000130F9` |
| 3 | OutsideEntranceMarker | `000130FB` |
| 4 | MapMarkerRefType | `0010F63C` |

`getWorldLocationMarkerForImpl(location)` uses `worldLocMarker`, else
`horseLocMarker`. If that marker is in an interior cell it takes the
**parent** location's `worldLocMarker` (one level only). If there is still no
marker it takes the first MapMarkerRefType special ref, or a
LocationCenterMarker that is in an exterior cell.

### `sendLocationFastImpl(location, tags, referenceCell)`

1. Destination marker: world marker, else center, inside entrance, outside
   entrance, map marker, else the raw `worldLocMarker`. No marker, or a
   disabled one, means the location is not sent.
2. Parents: `parentLoc` and `parentLoc->parentLoc` names only.
3. Flags: two bits per marker, `00` exterior, `01` interior, `10` missing:
   bits 0-1 inside entrance, 2-3 location center, 4-5 raw `worldLocMarker`,
   6-7 outside entrance.
4. Tags: the given tags plus `GetLocationTag()` of each keyword
   (a hard-coded keyword → tag table).
5. Special refs: `GetLocationSpecialRefsStringImpl()` writes
   `type:ref;type:ref` for the five types above, then appends the
   `worldLocMarker` **labelled as MapMarkerRefType**.
6. Cleared: `BGSLocation::IsCleared()`.
7. Worldspace name: from the center, inside entrance, outside entrance or map
   marker, in that order.
8. Global coordinates: the map marker, else the raw `worldLocMarker`, but only
   if its worldspace is one of `0000003C` (Tamriel), `0001A26F`, `0001691D`,
   `00037EDF`, `00016BB4`, `00016D71` (walled-city worldspaces that share
   Tamriel's coordinates). Else the parent location's world marker, if valid.
   Else `(0, 0)`.
9. Everything is logged as one `util_location_name|...` line with `/`
   separators.

### The legacy table (reference only, not imported)

Columns: `name, formid, region, hold, tags, factions, is_interior,
vanilla_location, coords, refs, cleared, updated_at, world, chim_added`.

What each column really holds, from the code above and the sample rows:

| Column | Real meaning | Notes |
|---|---|---|
| `formid` | Runtime FormID, decimal | For game rows, the `BGSLocation`. For `chim_added` rows it is usually the **anchor reference**, not a location: `1084813` = `00108D8D`, the ref listed in `refs`. Valid only for the load order it came from (`Forest Den` = `1A01F15C`). |
| `region` | Name of `parentLoc` | Not a region. |
| `hold` | Name of `parentLoc->parentLoc` | Often `Tamriel`; not a hold. |
| `tags` | Keyword tags, comma-terminated | `CUSTOM` on a curated row. |
| `is_interior` | The 8-bit marker flags of step 3 | `5` = inside entrance and center in interiors, world marker and outside entrance outdoors. `166` = only the center exists, inside. |
| `vanilla_location` | Whether the form comes from a base-game master | |
| `coords` | Global `(x, y)` of step 8 | `(0,0)` when unknown. |
| `refs` | `type:ref` pairs, runtime FormIDs | Has duplicates; the world marker is mislabelled as map marker. |
| `cleared` | `IsCleared()` when sent | Save-dependent state, not catalog data. |
| `world` | Worldspace full name | `Skyrim`, `Riften`, empty. |
| `chim_added` | Curated row added by hand | Several may share a parent location or anchor. |

## Design

### Principles

- A location row is identified by `location_id`, a server sequence.
- A game location is found by `(plugin, baseid)` of its `BGSLocation`, decoded
  from the rid by the ReferenceResolver against the active manifest. Rids are
  stored only for tracing.
- `(plugin, baseid)` is unique only among **game** rows. Curated and player
  rows may point at the same parent location or the same anchor reference.
- Raw game data (markers, cells, worldspaces, positions) is stored as the game
  sent it; the global position is **computed on the server** from those
  markers, so the rules can be fixed without asking the player to send
  everything again.
- Game data from the DLL never overwrites hand edits: overrides live in a
  custom table, like `ItemDescriptionCustom` and `NpcCustom`.
- Save-dependent state (cleared) is kept per playthrough, not in the catalog.
- Never resolve by name.

### Kinds of location

| `kind` | Source | Identity | Position |
|---|---|---|---|
| `game` | DLL harvest | `(plugin, baseid)` of the `BGSLocation`, unique | Computed from its markers, or inherited up the hierarchy |
| `curated` | Created by hand: **Create location here** in the Utilities window, then edited in the UI | `location_id` only | Its anchor reference, else its stored coordinates |
| `player` | Later: created by the player during play, for one playthrough | `location_id` only | Its anchor reference or the coordinates where it was created |

A curated or player location is a sub-area (Whiterun Stables Courtyard,
Solitude Dock Area) that usually hangs from a game location
(`parent_location_id`) and is placed by an anchor reference that every load
order has (a map marker, a center marker, a persistent ref).

### Tables

`core_location` (`Location`):

| Column | Notes |
|---|---|
| `location_id` | `BIGSERIAL` primary key. |
| `kind` | `game`, `curated`, `player`. |
| `plugin`, `baseid` | `BGSLocation` of a game row, `core_game_files.canonical_name` + 8 hex digits as in `core_npc_actor`. `NULL` for curated/player rows. Partial unique index `WHERE kind = 'game'`. |
| `name` | Full name from the game, or the curated name. |
| `editor_id` | When the DLL can read it. |
| `parent_location_id` | `parentLoc`, self reference, nullable. For curated rows, the game location they belong to. |
| `parent_plugin`, `parent_baseid` | The parent as received, so the link can be made when the parent arrives later. |
| `hold_location_id` | First ancestor with `LocTypeHold`, as `WorldObservation` already does in the DLL. Computed. |
| `keywords` | JSONB list of keyword editor IDs (`LocTypeDungeon`, `LocTypeDwelling`...). |
| `tags` | JSONB list of tags derived from the keywords on the server (replaces `GetLocationTag()`). |
| `anchor_plugin`, `anchor_baseid` | Reference that places a curated/player row. |
| `map_worldspace_id`, `map_x`, `map_y` | The computed global position (see below). Nullable. |
| `position_source` | `map_marker`, `world_marker`, `center_marker`, `parent`, `anchor`, `manual`, `none`. |
| `radius` | Optional, in game units, for curated sub-areas and "near" checks. |
| `source` | `dll_harvest`, `utilities`, `ui`, `player`. |
| `playthrough_id` | `NULL` for game and curated rows; required for player rows, which belong to one playthrough (decision 3). The goal is a single playthrough in the database. |
| `last_seen_rid` | Last rid the DLL sent, for tracing only. |
| `created_at`, `updated_at` | |

`core_location_marker` (`LocationMarker`): one row per special ref and per
`worldLocMarker` / `horseLocMarker`:

| Column | Notes |
|---|---|
| `location_id`, `marker_type` | `location_center`, `inside_entrance`, `boss_treasure`, `outside_entrance`, `map_marker`, `world_marker`, `horse_marker`. The world marker gets its own type instead of being labelled as map marker. |
| `plugin`, `baseid` | The reference. Unique per `(location_id, marker_type, plugin, baseid)`, so a marker listed twice is stored once. |
| `cell_plugin`, `cell_baseid`, `interior` | Parent cell, if any. |
| `worldspace_id` | `core_worldspace`, null in an interior. |
| `x`, `y`, `z` | Position in its worldspace or cell. |
| `disabled` | As read by the DLL. |

`core_worldspace` (`Worldspace`): `worldspace_id`, `plugin`, `baseid`,
`editor_id`, `name`, `parent_worldspace_id`, `map_worldspace_id`. The map
worldspace is the one whose coordinates it shares: Tamriel for Tamriel and the
walled cities, Solstheim for Solstheim, itself for others. Seeded with the
six worldspaces of the previous plugin and then filled from the DLL
(`TESWorldSpace::parentWorld` and its parent-use flags), so modded city
worldspaces work without a hard-coded list.

`core_location_custom` (`LocationCustom`): overrides by `location_id`: name,
tags, radius, description, hidden, a manual position. A harvest never touches
it.

`core_location_state` (`LocationState`): `(playthrough_id, location_id)`,
`cleared`, `gamets` of the observation. Updated by a harvest and by location
events. Kept per playthrough (decision 1). On a save load, last write wins and
the value is refreshed on the next visit or export (decision 4).

### Global position rule

Computed by `LocationPositionResolver` whenever a location or its markers
change, and again for its children:

1. A `map_marker` whose worldspace has a map worldspace: use it.
2. Else a `world_marker` (then `horse_marker`) in such a worldspace.
3. Else a `location_center` or `outside_entrance` outdoors.
4. Else walk up `parent_location_id`, up to 16 links (the DLL's
   `MAX_LOCATION_DEPTH`), and take the first ancestor with a position.
   The previous plugin went up only one level, so interiors such as the
   Silver-Blood Inn ended at `(0, 0)`.
5. Else no position (`none`), never `(0, 0)`.

Curated and player rows: the anchor's position when known, else the stored
coordinates (`manual`), else the parent's position.

Coordinates are only comparable inside one map worldspace; distance between
two map worldspaces is undefined.

## DLL contract (CHIM_4)

### Location records

The DLL reads locations on the game thread and sends them as records. The
same record shape is used by the bulk export and by the single upsert.

```json
{
  "rid": "000C342D",
  "name": "Hall of the Vigilant",
  "editor_id": "HallOfTheVigilantLocation",
  "parent_rid": "000xxxxx",
  "keywords": ["LocTypeDwelling"],
  "cleared": false,
  "markers": [
    {
      "type": "location_center",
      "rid": "0010F7BD",
      "cell_rid": "000xxxxx",
      "interior": true,
      "position": [1024.0, -512.0, 64.0],
      "disabled": false
    },
    {
      "type": "map_marker",
      "rid": "000C342A",
      "worldspace": {"rid": "0000003C", "editor_id": "Tamriel", "name": "Skyrim", "parent_rid": null},
      "interior": false,
      "position": [20037.6, 67241.6, 9800.0],
      "disabled": false
    }
  ]
}
```

- Every rid follows `../ReferenceResolver/README.md`: the manifest is sent
  first, rids are hex strings.
- Markers: the five special ref types above plus `world_marker` and
  `horse_marker`. A marker the DLL cannot look up is left out.
- The DLL sends no computed global coordinates, flags or tags: the server
  derives them.

### Endpoints

- `POST /api/v1/locations/batch`: `{"type":"locations.batch","export_id":"<uuid>","sequence":3,"final":false,"locations":[...]}`.
  At most 200 records per call. Idempotent upsert of game rows by
  `(plugin, baseid)`. Answers counts (`stored`, `unchanged`, `refused` with a
  reason per rid). `final: true` lets the server link parents that arrived out
  of order and recompute positions once.
- `POST /api/v1/locations/upsert`: one record, same rules. The DLL sends it
  the first time in a game session that the player enters a location, before
  the `location` context event, so new or modded locations appear without a
  full export.
- A location record is never deleted when it is missing from an export; it is
  only marked `last_seen` older. A plugin removed from the load order keeps
  its rows, as in `core_game_files`.

### Location context event

The payload of `location` events (`../ContextManager/README.md`) gains,
optionally:

```json
{ "position": { "worldspace_rid": "0000003C", "x": 17412.5, "y": -11381.7, "z": 0.0 } }
```

Only for exteriors. It is what makes "near X" possible when the location is
empty. `LocationObservation` checks it like the other observed fields.

### Utilities window (PrismaUI)

A **Locations** section in the Utilities window (`ui/UtilitiesView`,
`Data/PrismaUI/views/CHIM4/utilities.html`), built like the voice export
(`docs/design/voice-export.md`):

1. The button lists every loaded `BGSLocation`
   (`TESDataHandler::GetFormArray<BGSLocation>()`) once on the game thread and
   builds the records in small slices per frame, so the game does not stall.
2. Batches are sent one at a time; the next is built only after the server
   answered. A server that cannot be reached ends the export.
3. The section shows sent, stored, refused and skipped, with a Stop button.
   The export goes on with the window closed; a notification gives the summary.
4. **Create location here** (curated rows): name and radius typed in the
   window; the DLL sends the player's position and worldspace, the current
   game location as parent and the nearest persistent marker as anchor
   (`POST /api/v1/locations/curated`). The anchor is stored as plugin +
   baseid, so it survives load-order changes like everything else. Player
   locations (phase 7) reuse the same flow with the playthrough set.

## Server components

Under `managers/LocationManager/`:

- `LocationManager`: public contract used by the API, the ContextManager and
  the WorldManager: `upsertRecords()`, `resolveRid()`, `describe(location_id)`,
  `vicinity(position)`.
- `LocationRecordInput`: validates the wire records (types, rid format, limits,
  marker types, finite coordinates).
- `LocationReferenceResolver` (`ReferenceTypeResolver` for `location`):
  `(plugin, baseid)` → game `location_id`; registered in the
  `RuntimeReferenceResolver` map.
- `WorldspaceRegistry`: worldspaces and their map worldspace.
- `LocationPositionResolver`: the rule above.
- `LocationTags`: keyword editor ID → tag, as data (a JSON resource), not code.
- `VicinityFinder`: nearest positioned location in the same map worldspace.
- `bin/locations.php` (`status`, `recompute`).

Entities follow `../../core/dbmanager/PLAN.MD`: `AbstractLocation` +
`Location` + `LocationDAO`, and the same for markers, worldspaces, custom
overrides and state. The release schema includes all five tables.

## Integration

- **ContextManager**: `LocationEventNormalizer` asks the LocationManager for
  `payload.location_rid` and stores the `location_id`. An unknown location is
  kept in `unresolved_references` (`reference_type: location`) and resolved by
  `resolvePendingReferences()` after an upsert or export, as actors are today.
  Selection's "+2 same location" can also count a shared parent below the hold.
- **Leaving a location**: when a `location` event has no location and has a
  position, `VicinityFinder` picks the nearest positioned location (curated
  rows first when inside their radius) and the server stores
  `payload.vicinity = {location_id, relation, distance}` (`relation`: `near`,
  `around`, `wilds`). The wording ("near Whiterun", "in the surroundings of
  Whiterun", "in the wilds of Eastmarch") is written by the PromptManager
  templates from `vicinity`, not stored in the event (decision 7); the stored
  `text` stays today's `Player left {last named location}.` so older readers
  keep working. Radii are
  ConfigManager settings: `location.near_radius` (default 4096 units, one
  exterior cell) and `location.around_radius` (default 12288). Further than
  that, `wilds` with the hold of the nearest location, else no vicinity.
- **WorldManager**: `describe()` gets the name, parent chain and hold from the
  LocationManager when the request has a resolved location, instead of the
  hold string the game sent. The game's values stay as fallback.
- **Edit API and UI**: entity `location` in `/api/v1/edit`. Game rows are
  read-only except through `LocationCustom`; curated and player rows have full
  CRUD. The UI lists locations with filters (kind, hold, parent, tag), shows
  markers and the computed position with its source, and lets you edit
  curated rows (name, parent picked by ID from a list, anchor, radius,
  coordinates).
- **OghmaManager**: may later match articles by `location_id` instead of by
  name. Not part of this plan.

## Phases

1. **Data model and resolver**: migration, entities, DAOs,
   `LocationReferenceResolver`, `WorldspaceRegistry`, `LocationPositionResolver`,
   `POST /api/v1/locations/batch` and `/upsert`, tests.
2. **DLL export**: record builder (game thread), Utilities section, batching,
   upsert on first entry per session. Contract in this directory's `README.md`.
3. **Context integration**: `location_id` on location events, pending
   resolution, WorldManager description and hold from the hierarchy.
4. **Curated locations**: **Create location here** in the Utilities window and
   `POST /api/v1/locations/curated`.
5. **Edit API and UI** for locations and overrides.
6. **Vicinity**: position in location events, `VicinityFinder`, settings,
   narrative text. NPC positions on the map can reuse the same
   `(map_worldspace, x, y)` model.
7. **Player locations**: creation from the game and the UI.

Phases 1 and 2 can be built in parallel once the wire record is agreed.

## Tests

- Decoding of location, marker, cell and worldspace rids at different load
  indices, and ESL.
- Upsert idempotence; a changed load order updates nothing but the traced rid.
- Two curated rows with the same anchor and parent; one game row per
  `(plugin, baseid)`.
- Duplicate markers in one record are stored once.
- Position rule: map marker in Tamriel; city worldspace sharing Tamriel;
  interior child taking a grandparent's position; nothing found gives `none`.
- Parent arriving after the child in the same export.
- Curated location: anchor and parent stored as plugin + baseid; still
  resolved after the load order changes.
- Location event: resolved, unresolved then resolved after an upsert.
- Vicinity: near, around, wilds, other map worldspace ignored.

## Decisions

Taken by Augusto on 2026-11-09:

1. `cleared` is kept per playthrough (`core_location_state`).
2. An unknown location reaches the server by the DLL's upsert on first entry,
   not by a GameRpc call.
3. Player locations belong to one playthrough (`playthrough_id`). The goal is
   to keep a single playthrough in the database.
4. `LocationState` on save loads: last write wins, refreshed on the next visit
   or export.
6. Nothing is imported from the legacy table: the catalog is generated anew
   with the Utilities window export, and curated rows are created again by hand.
7. The "near" / "surroundings" / "wilds" wording lives in the PromptManager
   templates; the event stores only the structured `vicinity`.

## Open decisions

5. Radii defaults (`4096` / `12288` units) and whether curated rows need their
   own radius from the start.

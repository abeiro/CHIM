# Location export (Utilities window)

Status: implemented 2026-11-09 (`features/locations/LocationExport`, `ui/UtilitiesView`). Not built or tested in game yet.
Server side: `POST /api/v1/locations/batch` and `POST /api/v1/locations/upsert` in chevo
(`managers/LocationManager/README.md`, plan in `managers/LocationManager/PLAN.md`).

## Why

NPCs need to know where they are and where other places are: the location, its parents (the dungeon inside a hold),
its hold and a position on the world map. The previous CHIM plugin sent locations with `sendLocationFast` and placed
them with `getLocationCenterMarker` (Plugin/Papyrus.cpp), keyed by load-order FormIDs. The new catalog on the server
is built only from this export; nothing is imported from the old table.

## What the export does

1. The **Send locations** button in the Utilities window lists every loaded `BGSLocation` with a full name on the
   game thread. Unnamed locations are never sent (the server refuses them too): a child of one gets the nearest
   named ancestor as `parent_rid` instead, so the hierarchy skips over it.
2. Batches of 100 records are built on the game thread and posted to `/api/v1/locations/batch`; the next batch is
   built only after the server answered, as in the voice export. Each batch carries a random `export_id`, a
   `sequence` and `final` on the last one.
3. A record holds what the game knows, with `rid` references so the server can store them by plugin and local
   FormID (independent of the load order):

   ```json
   {"rid": "...", "name": "Bleak Falls Barrow", "editor_id": "BleakFallsBarrowLocation",
    "parent_rid": "...", "keywords": ["LocTypeDungeon", "LocTypeDraugrCrypt"], "cleared": false,
    "markers": [{"type": "map_marker", "rid": "...", "cell_rid": "...", "interior": false,
                 "worldspace": {"rid": "0000003C", "editor_id": "Tamriel", "name": "Skyrim", "uses_parent_map": false},
                 "position": [x, y, z], "disabled": false}]}
   ```

   Markers come from the location's special references (`BGSLocationRefType` 0x1BDF1 location center, 0x130FC
   inside entrance, 0x130F9 boss treasure, 0x130FB outside entrance, 0x10F63C map marker) plus the world and horse
   markers. A reference that is not in memory is sent by `rid` only. Worldspaces say whether they use their
   parent's map (the walled cities in Tamriel), so the server can compare positions across them.
4. The server works out parents, the hold, tags and the map position, and answers with stored and refused counts.
   The window shows them; Stop ends the export after the batch on its way. A notification gives the summary.

## First entry

The first time the player enters a named location in a game session (process), `ContextEvents` sends that one location to
`/api/v1/locations/upsert` before the location event that names it. `ApiClient` keeps the order, so the server can
give the event its stable location ID even for locations added by a mod after the last full export. The upsert also
carries the cleared flag for the current playthrough.

## Not done yet

Curated locations ("Create location here"), editing in the UI and positioning NPCs near or around a location are
later phases of the server plan.

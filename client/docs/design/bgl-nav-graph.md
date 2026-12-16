# Background Life navmesh graph: real travel times

Status: built (slice 1). Server side: chim `managers/BglManager/README.md`, "Travel routes on the navmesh".

Background Life used to estimate a trip as the straight line between two places at 14,400 units per game hour. That
crosses mountains and lakes: Riverwood to Ivarstead is 4.0 h in a straight line and about 10 h on foot round the
Throat of the World. chim.dll now gives the server the navmesh graph of the player's load order, and the server finds
real walking routes on it. The engine still walks the NPC with CHIM.esp's Travel package; only the estimate, the
prompt's "~N h away", the map's route line and the courier delay change.

## What the graph is

- **Nodes**: every navmesh of the game's navigation map (`NAVI`, `RE::NavMeshInfoMap`), which the engine merges across
  the load order at data load. Each node keeps the navmesh's approximate centre and its frame: the worldspace outdoors,
  the cell indoors. Navmeshes of plugins removed from the load order are not in it.
- **Edges**, undirected:
  - the navigation map's own links between navmeshes (`adjacentMeshesArray`);
  - the edge links of each navmesh record in the plugin files (`NAVM.NVNM`, read with skqe). The game decodes these only
    for loaded cells, and without them Tamriel splits into about 3,000 islands (Riverwood cannot reach Ivarstead). The
    record that wins is the last one in the load order; a deleted record removes its links;
  - doors: a navmesh with a door (`connectedDoorsArray`, a `PathingDoor` and its door reference) is joined to the
    navmesh of the door that one leads to (`ExtraTeleport`).
  Links to a navmesh that is not in the navigation map are dropped.

On Skyrim.esm the result joins Tamriel into one part of about 9,140 navmeshes.

## Threads

1. **Game thread, kDataLoaded** (`BglNavGraph::start()`): copies the navigation map
   (`BSNavmeshInfoMap::GetAllNavMeshInfo`), resolves door references and lists the load order with each plugin's FormID
   slot (`PluginForms::formId`, light plugins and VR included). Plain data only leaves this step.
2. **Worker thread**: reads the file links (`NavmeshLinks`, about 30 s for Skyrim.esm and the four DLC files), or takes
   them from the cache; builds the graph; then waits for a compatible server.
3. **Each compatible handshake** (`ServerHandshake` calls `onServerReady()`): the worker sends
   `{"type": "bgl.nav.graph.check", "signature"}`; when the server answers `known: false` it sends the graph. Both go
   through `ApiClient::postNavGraph`, outside the ordered request queue, so dialogue never waits behind them.

kDataLoaded is never blocked by the files. Any failure (no navigation map, a plugin that cannot be read, a server that
refuses) leaves the server without this graph, and travel keeps the straight distance.

## Cache

`chim_navmesh_links.bin` in the SKSE log folder holds the file links of one load order. Its key is the plugin names in
load order with each file's size and write time; any change reads the files again. The navigation map and doors are
read from memory at every start, so only the slow part is cached. A load order with a plugin that could not be read is
not cached.

## Upload

`POST /api/v1/bgl/nav-graph`:

```json
{"type": "bgl.nav.graph", "signature": "<16 hex>", "plugins": ["Skyrim.esm", "..."],
 "frames": [{"rid": "0000003C", "interior": false}, "..."],
 "nodes": [frame, x, y, z, "..."], "edges": [a, b, "..."]}
```

Nodes are in FormID order, coordinates rounded to whole units; edges are sorted node index pairs. The signature is a
64-bit FNV-1a hash of everything after it, so the same load order always gives the same signature. Skyrim.esm alone
gives about 0.5 MB (15,462 nodes); with the DLC and a large mod list about 1 MB. Limits on both sides: 100,000 nodes,
400,000 edges, 20,000 frames, 8 MB body.

## Log lines

- `bgl_nav_graph_memory navmeshes= doors= door_links= plugins= ms=`: the game-thread copy.
- `bgl_nav_links_read ... ms=` or `bgl_nav_links_cached navmeshes= ms=`: the file links.
- `bgl_nav_graph_built nodes= frames= edges= file_edges= door_links= components= largest= tamriel_largest= tamriel_nodes=`:
  `tamriel_largest` should be close to `tamriel_nodes`.
- `bgl_nav_graph_ready signature= bytes= ms=`, then `bgl_nav_graph_known` or `bgl_nav_graph_uploaded`.

## Third-party code

skqe (Cecell, GPL-3.0) is linked into chim.dll as a library, with the bsa-reader and beth-asset-metadata libraries it
builds (GPL-3.0) and SQLite (public domain); see `THIRD_PARTY_NOTICES.md`. Only the NAVM.NVNM pattern of skqe's
catalog is built into the DLL, at configure time.

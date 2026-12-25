# Server plugins plan

The full design (contracts, hook catalog, lifecycle, isolation, versioning,
examples) was agreed with the project owner on 2026-11-03. Decisions:

1. Server add-ons are called **plugins**; "plugin" stays for the Skyrim load order.
2. Plugins may have their own tables and entities, in their own schema `plugin_<snake id>`.
3. Plugins may add HTTP routes (under `/api/v1/plugin/<id>/`) and change existing
   ones through the `api.request` and `api.response` filters. (The released
   plugin API has neither filter; plugins keep their own routes.)
4. Plugins run in-process with full trust, as the old `ext/` plugins did.
5. The server ships no plugins. Plugins come from the game mod or are installed by the user.
6. All plugin data on an NPC lives in one column: `plugin_extended_data`
   was renamed to `plugins_data`.

## Phases

1. **Host core** — done: public API, manifest reader, `core_plugins`,
   compiled registry, `PluginHost` with failure containment and timing,
   `bin/plugins.php`, and the `plugins_data` rename.
2. **Dialogue and API hooks** — done: payload classes, every filter and
   `app.boot` connected, `api.request` / `api.response` around the router,
   `/api/v1/plugin/<id>/...` routes, context section providers, extra answer fields.
   The released plugin API has no `app.boot`, `api.request` or `api.response`, and
   replaced context section providers with `promptSection()`.
3. **Deferred events, workers and actions** — done: `core_plugin_events` and
   the `plugin-events` worker (retries with backoff, given up after 5
   attempts, `bin/plugins.php events` / `retry-events`), every deferred
   event and `save.created` / `save.loaded` connected, plugin workers in
   `WorkerRegistry` as `<id>:<name>`, action providers. Plugin actions are
   offered next to the built-in ones of `ActionsManager`, which refuses a
   plugin action with a built-in name.
4. **Data and UI** — done: `npcData()` / `setNpcData()`, the key/value store,
   `plugin_` tables through checked SQL migrations and a plugin
   EntityManager, settings changed through `/api/v1/plugins` (which also
   lists, enables, disables, upgrades and uninstalls) and the CLI, uninstall
   with or without data. Settings are global only: the manifest has no
   `per_profile` or `per_npc` flag and refuses unknown setting fields. A plugin
   keeps per-NPC choices in its own `npcData()` and lets the user edit them in
   its manifest `npc_tab`, a tab of its own in the core NPC editor. One
   settings form (`PluginSettings::form()`) is drawn on Server Plugins and in
   the in-game Plugins window.
5. **First port** — done, then removed from the repo: `plugins/time-awareness` (3.0.0), the port of the
   old `ext/time_awareness`, keeps the first and last talk with the player in
   each NPC's `plugins_data` entry (so it follows saves), records talks on
   `dialogue.reply.completed` and adds the `time_since_last_talk` section.
   For it, `ContextSectionsPayload` gained the NPC and speaker names and the
   speaker id, and `DialogueReplyCompletedEvent` the dialogue's gamets.
6. **Distribution**: delivered by the game mod. Build step 1 is done: the
   server half ships as a loose folder in `Data/CHIM/Plugins/`,
   `chim.dll` syncs it, and chim installs it into the plugin store, runs
   its migrations and enables it (`PluginSync`, full sync, sticky off,
   bundled-versus-mod rule, downgrades through `.down.sql`, worker reload,
   health `plugins` map, `bin/plugins.php pack`). The spec and the later
   steps (UI pages, the Plugins page, talking to the game) are in CHIM
   [`client/docs/plugins/`](../../../client/docs/plugins/README.md).

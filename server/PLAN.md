# CHIM Evolution — Project Plan

## 1. Purpose

CHIM Evolution is a backend for a Skyrim AI mod. It provides an interface between the Skyrim DLL, game data, AI services, and supporting systems.

The goal is to build a modular, maintainable system that is easy to understand, extend, and work with.

## 2. Core Principles

- **Keep it simple.** Prefer straightforward, readable code over unnecessary abstractions.
- **Design for developers.** Common operations should be easy to perform and understand.
- **Use object-oriented programming.** Organize game entities, system entities, and services according to their responsibilities.
- **Centralize database access.** All database connections and shared database functionality must go through `core/dbmanager`.
- **Persist important data.** Game entities and system data should support straightforward retrieval, modification, and storage.
- **Keep the system local.** The initial design targets a local installation, not a cloud service.
- **Leave room to evolve.** Define the general architecture first; refine implementation details as each component is developed.

## 3. Technology Stack

- **Backend:** PHP
- **Web server:** Apache
- **Database:** PostgreSQL
- **Communication:** HTTP and WebSocket notifications
- **Data exchange:** JSON
- **AI integrations:** Pluggable providers for LLM, TTS, STT, translation, image recognition, and other capabilities as needed.

## 4. Main Components

### API

`api/index.php` is the main entry point for requests coming from the Skyrim DLL.

It validates and dispatches requests to the appropriate component. Interactive operations, especially dialogue generation, must avoid unnecessary processing overhead.

### Game and System Entities

Entities represent persistent data in the application.

They are divided conceptually into two groups:

- **Game entities:** NPCs, NPC templates, the player, factions, and game events, such as an NPC dying or attacking an animal.
- **System entities:** Game sessions, message records, connector configurations, and other data belonging to CHIM itself.

Entity managers, such as `NpcMaster`, should provide convenient methods to retrieve, modify, and save entity data without requiring callers to deal directly with SQL.

Detailed entity conventions will be documented separately under `core`.

### Dialogue

Dialogue handles interactive conversations and other operations that generate NPC speech.

It communicates with the configured AI providers and passes generated output to `MessageHandler`. Dialogue generation does not depend on the background-worker system.

Where supported, text and audio should be generated progressively so the DLL can begin processing a response before the entire generation process finishes.

### MessageHandler

`MessageHandler` manages the response queue.

It is responsible for enqueuing available output, retrieving requested responses, and tracking the information needed to manage response freshness.

The queue must support different message types, not just dialogue. Its detailed data structure and JSON payloads will be defined later.

New player input invalidates previous dialogue generation across the game. Other events that generate dialogue, such as a player levelling up, do not automatically invalidate existing output.

### Notification Server

`bin/notify-server.php` provides WebSocket notifications to the Skyrim DLL.

When a response becomes available, the API uses an internal endpoint to notify the server. The server then notifies the DLL that a specific response can be retrieved.

The DLL makes a separate request to obtain the response. It does not need to maintain long-running HTTP requests or manage backend processing jobs.

### AI Drivers

Drivers provide a consistent way for the application to integrate different AI providers and services.

The initial driver groups include:

- `drivers/llm`
- `drivers/tts`
- `drivers/stt`
- `drivers/itt`

Additional capabilities, such as translation, can be organized as the project evolves.

### Workers

Workers handle long-running background tasks that do not belong in the interactive request path, such as NPC memory generation, profile updates, and background maintenance.

Each worker is run once by `bin/worker.php`, does a bounded amount of work, and exits; its progress comes from the data, so it can be repeated or stopped at any time. `bin/worker-supervisor.php`, a long-running process like `notify-server.php`, schedules them. Rules, the command, and the memory workers are described in [`workers/README.md`](./workers/README.md).

### Plugins

Server plugins add behaviour through hooks with typed values, without core code knowing them. Each lives in `plugins/<id>/` with an `plugin.json`; the host in `managers/PluginManager` loads only the enabled ones that declared the hook being run, isolates their failures, and switches off one that keeps failing. See CHIM_4 [`client/docs/plugins/`](../client/docs/plugins/README.md) and [`managers/PluginManager/PLAN.md`](./managers/PluginManager/PLAN.md).

## 5. Request and Response Flow

The general interactive flow is:

1. The DLL sends an HTTP request and closes it.
2. The API dispatches the request to the appropriate component.
3. The component processes the request and generates its result.
4. `MessageHandler` adds available output to the response queue.
5. The API notifies `notify-server.php` through an internal endpoint.
6. The notification server alerts the DLL through WebSocket.
7. The DLL requests the identified response and processes it according to its type.

This approach keeps DLL requests short while allowing dialogue generation to continue for as long as necessary.

## 6. Data and Persistence

PostgreSQL is the central persistence layer.

All database access must go through `core/dbmanager`. Persistent entities should provide simple, consistent ways to retrieve and update their data.

Tables named `core_*` use the Doctrine mapped Abstract entity, business entity
and DAO approach. Specialized tables outside that approach use another name.
The prefix describes persistence ownership, not simply membership in CHIM.
See [the database architecture](core/dbmanager/PLAN.MD) and
[the existing-exception alignment plan](core/dbmanager/CORE-ENTITY-ALIGNMENT.md).
Existing exceptions require explicit data-preserving changes; this rule does
not authorize automatic renames or schema updates.

Top-level code (the API, `lib`, `drivers`, workers, and scripts under `bin` and `tests`) uses only the system entity classes in `core/entities/system`, such as `TtsConnector` or `QueuedMessage`. It never calls the DAO classes in `core/dbmanager/dao` and never refers to the mapped `Abstract*` classes in `core/entities/base`. When top-level code needs something a system class does not offer yet, add a method to that system class rather than reaching past it. DAOs and `Abstract*` classes are used only inside `core/entities` and `core/dbmanager`.

Generated audio files will be stored in the cache, with their paths and relevant metadata stored in the database.

The response queue will include general message information, such as the session identifier, request and completion timestamps, message type, unique identifier, and a JSON payload. Its final structure remains open.

## 7. Project Structure

The initial directory structure will follow these responsibilities:

- `api/` — HTTP entry point and request dispatch.
- `ui/` — Configuration and management interface.
- `core/dbmanager/` — Centralized database access.
- `core/entities/` — Game and system entities.
- `core/` services — Application logic and orchestration.
- `config/` — Application configuration.
- `drivers/` — AI providers and external service integrations.
- `lang/` — Language resources and translations.
- `log/` — Application logs.
- `assets/` — Static resources.
- `cache/` — Temporary files, including generated audio.
- `workers/` — Background workers.
- `plugins/` — Server plugins, one folder each.
- `bin/` — Supporting processes, including `notify-server.php`.
- `lib/` — Shared libraries and supporting code.

The structure may evolve as responsibilities become clearer.

## 8. Development Approach

Development should proceed incrementally:

1. Establish the application structure, configuration, and database access.
2. Implement the core entities and their persistence conventions.
3. Build the API and notification flow.
4. Implement `MessageHandler` and the response queue.
5. Integrate dialogue generation and progressive audio output.
6. Add the configuration UI and additional AI drivers.
7. Introduce background workers and other advanced features when their requirements are clear.

Detailed component documentation should live alongside the relevant code, particularly under `core`.

## 9. Recent Changes

- **Books.** `core_book` keeps the text of every book, note or letter the player reads, once and for every playthrough; each read is a `book.read` context event recorded by the ContextManager, so it follows the save timeline like every event. `source` (`game` now, `dynamic` later for notes written outside the game) and `source_key` identify each text.
- **Workers and NPC memory.** Workers now exist (see Workers above). Long-term memory lives in `core_memory`. Context windows are summarized there by `memory-context`, and diaries, thoughts and letters will be copied there by `memory-sources`. `middle-term` keeps each NPC's last summaries in `core_npc.extended_data.middle_term_memory`, so loading a save restores them with the NPC row. Memories after the save point are deleted on save and load. Recollections (internally middle-term) are on unless an explicit false is stored globally, on the NPC defaults profile, on a profile, or on the NPC. Connector 0 leaves the Recollections worker idle. Each memory task has its own LLM connector setting.
- **Edit API.** `/api/v1/editing` gives the UI and MCP one generic way to describe and edit the exposed entities, built on the Doctrine mapping.
- **Dialogue.** A reply to several listeners is split into lines that rotate among them. Player nicknames are read from `metadata.player_aliases` on the profile and the NPC. A TTS failure now only loses the audio, and the line is still delivered as text.
- **Migrations.** They build a new, empty database without errors.
- **Plugins.** `core_plugins` records installed server plugins; `core_npc.plugin_extended_data` became `plugins_data`, including in the NPC states kept for save points. Deferred plugin events wait in `core_plugin_events` until the `plugin-events` worker delivers them; plugins can also add workers (`<id>:<name>`) and NPC actions. They keep data in `core_plugin_store` and in their own `plugin_` tables, created by checked SQL migrations recorded in `core_plugin_migrations`; `/api/v1/plugins` manages them.

## 10. Guiding Rule

**Build a simple, fast, and maintainable foundation first.**

The main architecture should establish responsibilities and communication paths without locking the project into premature implementation decisions. Components should remain easy to understand, test, and extend as CHIM Evolution grows.

DO NOT ASSUME project is deployed at a root level. 
http://localhost/chim/
http://localhost/
http://localhost:80/

all are valid.

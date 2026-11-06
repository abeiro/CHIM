# CHIM 4 (SKSE plugin)

`chim.dll` is a 64-bit SKSE plugin for Skyrim built on CommonLibSSE-NG. The project is being
rebuilt from scratch. Source layout:

| Folder | Holds |
| --- | --- |
| `src/plugin.cpp` | Entry point: starts the modules in order |
| `src/core/` | Code shared by the whole plugin: settings (`chim.ini`), the log and `AgentRegistry` (known NPCs) |
| `src/audio/` | Voice playback: `AudioManager` (XAudio2 on its own thread) and `WavData`; `Microphone` (WASAPI recording for push-to-talk) |
| `src/net/` | Server communication: `ApiClient` (HTTP API) and `ServerSocket` (WebSocket) |
| `src/ui/` | PrismaUI views: `ChatView` (the chat window), `UtilitiesView` (tools such as the voice export, [docs/design/voice-export.md](docs/design/voice-export.md)) and the PrismaUI SDK header |
| `src/skyrim/` | Game engine integration: `GameEvents` holds every event subscription, `Papyrus` the native functions offered to scripts (`papyrus/Source/CHIM_Functions.psc`) |
| `src/features/` | One folder per feature, such as `references/ReferenceResolver` (plugin manifest and `rid`) , `npcs/NpcRegistration`, `saves/SaveState` , `context/ContextEvents`, `speech/SpeakerManager` (with `LipSync`) and `voices/VoiceExport` |

Threads: only `src/skyrim/` and the features it calls touch engine objects, on the game thread.
Network work runs on the `ApiClient` and `ServerSocket` worker threads.

- Build and deploy: [docs/build-and-deploy.md](docs/build-and-deploy.md).
- Push-to-talk speech input: [docs/design/push-to-talk.md](docs/design/push-to-talk.md).

Save and load readiness: each load or new game starts a new local load epoch (`core/LoadEpoch`) and
the plugin stays not ready until the server's receipt confirms that exact load (`saves/SaveSync`).
Requests, replies, speech and chat input of a replaced game are withdrawn or dropped. This needs the
guarded save endpoints and `GET /api/v1/save/state`; an older server leaves the plugin not ready.
A save whose answer is unknown (timeout, 500, 503, or an answer that could not reach the game
thread) suspends readiness until its receipt and the load's original activation are read back, with
one shared budget of three reads. A rejected, malformed or unconfirmable answer, or a lost answer of
the current load, blocks synchronization until the player loads a save; that load first reads the
uncertain operation back read-only and never resends it. A chat draft survives a temporary
suspension of the same load, but nothing is sent until the load is ready again; a real load clears
it. The chat page must be the matching CHIM version (it is checked before the chat opens).
A typed line stays in the chat box until the plugin reports it was queued for the server (not that
the server answered); a line refused because the load is not ready yet, nobody can listen or the
queue is full is kept with a status line and is only sent again when the player presses Send. Each
line has a page id and a growing request number, so a repeated or late line is never sent twice; if
its outcome was lost, reopening the chat asks for it again without resending. Not verified in game.
Dialogue requests carry the confirmed load of the epoch the line was typed or push-to-talk started
in (`playthrough_id`, `load_generation`, `client_load_id`), never the load current at send time.
They need a server whose `GET /api/v1/save/state` advertises `capabilities.dialogue_origin` = 1;
without it saves still synchronize but dialogue is refused locally. A `409 stale_load` ends
readiness and re-reads the load's activation with the same three-read budget; the line is never
resent. A `409 origin_required` stops dialogue until the next load. Not verified in game.
WebSocket frames and server-side writes carry no load identity yet, so a late frame of an old game
cannot be told apart from a new one; that needs later server work. Not verified in game.
NPC registration is guarded: each `npc.add` is one operation with its own UUID, the confirmed load
(`playthrough_id`, `load_generation`, `client_load_id`) and `registration_protocol` 1, its body frozen
so every retry sends the same bytes. Without a confirmed load origin nothing is sent and the NPC
waits (a manual activation shows why); there is no legacy fallback, so this needs a server with the
guarded `npc/add` and `GET /api/v1/npc/receipt`. An NPC has at most one open operation; renames and
manual activations that arrive meanwhile are coalesced and sent after it settles. A lost or uncertain
answer is checked through the operation's receipt before the same operation is sent again. Every
operation is limited to 3 POSTs and 3 receipt reads, at most 16 claims per 2 s pass and 32 held at
once, and at most 64 open operations; when the limits run out the NPC stays unregistered until the
next load or a manual activation. While the HTTP link looks down only one probe request is made every
30 s. Transfer observations copy each NPC's registration reference at capture; they are still never
sent. Not verified in game or against a live server.

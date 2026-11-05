# CHIM 4 (SKSE plugin)

`chim.dll` is a 64-bit SKSE plugin for Skyrim built on CommonLibSSE-NG. The project is being
rebuilt from scratch. Source layout:

| Folder | Holds |
| --- | --- |
| `src/plugin.cpp` | Entry point: starts the modules in order |
| `src/core/` | Code shared by the whole plugin: settings (`chim.ini`), the log and `AgentRegistry` (known NPCs) |
| `src/audio/` | Voice playback: `AudioManager` (XAudio2 on its own thread) and `WavData`; `Microphone` (WASAPI recording for push-to-talk) |
| `src/net/` | Server communication: `ApiClient` (HTTP API) and `ServerSocket` (WebSocket) |
| `src/ui/` | PrismaUI views: `ChatView` (the chat window) and the PrismaUI SDK header |
| `src/skyrim/` | Game engine integration: `GameEvents` holds every event subscription, `Papyrus` the native functions offered to scripts (`papyrus/Source/CHIM_Functions.psc`) |
| `src/features/` | One folder per feature, such as `references/ReferenceResolver` (plugin manifest and `rid`) , `npcs/NpcRegistration`, `saves/SaveState` , `context/ContextEvents` and `speech/SpeakerManager` (with `LipSync`) |

Threads: only `src/skyrim/` and the features it calls touch engine objects, on the game thread.
Network work runs on the `ApiClient` and `ServerSocket` worker threads.

- Build and deploy: [docs/build-and-deploy.md](docs/build-and-deploy.md).
- Push-to-talk speech input: [docs/design/push-to-talk.md](docs/design/push-to-talk.md).

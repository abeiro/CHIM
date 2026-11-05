# Voice export (Utilities window)

Status: implemented 2026-11-05 (`features/voices/VoiceExport`, `ui/UtilitiesView`). Not yet tested in game.
Server side: `POST /api/v1/tts/voice-sample` in chevo (`api/v1/tts/README.md`).

## Why

TTS providers that clone a voice from a sample (PocketTTS through audio.cpp) need a WAV of each game voice.
Without it audio.cpp answers HTTP 500 for voices such as `femalenord`. The previous CHIM plugin had
`sendAllVoices` (Plugin/Papyrus.cpp) for this; it is migrated here and started from a new PrismaUI window,
**Utilities**, separate from the chat (`[Utilities] ToggleKey`, default 80 = Numpad 2).

## What the export does

1. On the game thread it lists every loaded `BGSVoiceType` once, by key: the lowercase editor ID with spaces as
   `_`, the same value `npc.add` sends as `voice_id`.
2. A voice type with a bundled sample (`VoiceSampleList.h`, the previous plugin's list of 134 hand-picked files,
   mostly vanilla and DLC voices whose dialogue is inside .bsa archives) uses it.
3. The others are searched for on a thread of its own in `Data/Sound/Voice/<plugin>/<editor ID>/`; the largest
   `.fuz`, `.xwm` or `.wav` is taken, as before (usually the longest line; the server keeps the first 15 s).
4. Samples are then read one at a time through the game's file system (`BSResourceNiBinaryStream`, game thread) and
   sent base64 encoded:

   ```json
   {"type": "tts.voice_sample", "voice_id": "femalenord", "format": "fuz",
    "source_path": "Sound\\Voice\\Skyrim.esm\\FemaleNord\\....fuz", "audio": "..."}
   ```

   The next sample is read only after the server answered, so the game does not stall and the `ApiClient` queue
   never fills. A server that cannot be reached ends the export; a sample the server refuses is counted as failed.
5. The window shows the progress (stored, failed, voice types without a sample) and has a Stop button. The export
   goes on with the window closed, and a notification gives the summary when it ends.

## Differences from the previous plugin

- No 30 second limit: there is no Papyrus call waiting for the result.
- The bundled sample wins over a loose file for the same voice type (before, a later loose-file upload replaced it).
- Not migrated yet: samples taken from dialogue the player has heard (`AudioFilesBufferManager`), which covered mod
  voices that only exist inside archives, and the per-NPC upload when an NPC is registered. Such voice types are
  reported as "without a sample".

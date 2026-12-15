# Voice export (Utilities window)

Status: implemented 2026-11-05 (`features/voices/VoiceExport`, `ui/UtilitiesView`). Not yet tested in game.
Server side: `POST /api/v1/tts/voice-sample` in chim (`api/v1/tts/README.md`).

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
- The export reports voice types whose dialogue is only inside archives as "without a sample".

## Upload on NPC registration

As the previous plugin did, each registered NPC's voice type gets its sample without the export
(`VoiceExport::sendForNpc`, called after `npc.add` is queued). The first NPC of a voice type in a game session
starts it: the bundled sample, else the largest loose file. A voice type with neither waits, and the first line
heard in game from a speaker of that voice type supplies the sample, with its text as `reference_text`
(`VoiceExport::onTopicBegin`). This replaces the previous plugin's `needsVoiceSample` and `AudioFilesBufferManager`.
These uploads send `"keep_existing": true`, so a sample already stored by the export or TTS Studio is never replaced.
They run one at a time on a short thread outside the ordered request queue, so dialogue requests never wait for them.
A failed upload is tried again the next time an NPC of that voice type registers.

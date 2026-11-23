# Request to the server: tell CHEVO when an AI line was spoken

Status: DLL side implemented 2026-10-29 (features/dialogue/DialogueResults::reportSpoken); server side requested. Based on a read of CHEVO's dialogue flow
(`api/v1/dialogue/request.php`, `managers/ContextManager/`); nothing here exists yet.

## Why

AI replies are stored by the ContextManager as `dialogue` events with status `pending` until they are
heard. `ContextManager::markDialogueSpoken(eventId, SpeechConfirmation, reason)` exists, but nothing calls
it, and the game has no way to say "this line was played". Rechat already marks prefetched lines as
`assumed` on the server; this request covers every other line.

## What the DLL does today

1. WebSocket `{"type":"message_available","message_type":"dialogue","message_id":N,...}`.
2. `GET /api/v1/messages/{N}` → `dialogue.result`; the audio is downloaded from
   `ApiUrl/cache/audio/<speech.audio_file>`.
3. SpeakerManager plays it and knows, for each line, whether it finished, was interrupted (the speaker
   died or unloaded, a save was loaded, `stopAll`) or was skipped (speaker not loaded).

## Proposal

`POST /api/v1/dialogue/spoken`, one line per request, sent when SpeakerManager finishes the line:

```json
{
  "type": "dialogue.spoken",
  "playthrough_id": "3f2b8c1e-6a4d-4f7e-9b1a-2c5d8e0f4a77",
  "message_id": 42,
  "request_id": "origin_request_id from dialogue.result",
  "chain_id": "…",
  "status": "spoken",
  "gamets": 123456,
  "gametm": 987654
}
```

| Field | Notes |
|---|---|
| `message_id` | The ID the DLL fetched; the server maps it to the `dialogue` context event. |
| `status` | `spoken` (played to the end), `interrupted` (stopped part way), `skipped` (never played). |
| `gamets`, `gametm` | When the line ended, same scales as everywhere else. |

Server behaviour:
- `spoken` → `markDialogueSpoken(eventId, Confirmed)`.
- `interrupted` → either `markDialogueSpoken(..., reason: "interrupted")` or `cancelDialogue`; the
  server decides whether a half-heard line belongs to the context.
- `skipped` → `cancelDialogue`.
- A line that is no longer `pending` (rechat already assumed it, or a load cancelled it) is ignored
  without error, as `markDialogueSpoken` already does.
- Answer `200 {"type":"dialogue.spoken.recorded"}`; `404` for an unknown message; `409
  inactive_playthrough` as in ContextManager.

## Optional timing (added 2026-11-20)

The report of an NPC line may carry how long the game took with it, for the server's latency page:

```json
"timing": {"fetch_ms": 42, "download_ms": 118, "queue_wait_ms": 30, "audio_ms": 3410}
```

| Field | From | To |
|---|---|---|
| `fetch_ms` | the `message_available` frame arriving | the message fetched |
| `download_ms` | the audio download starting | the audio downloaded (left out for a text-only line) |
| `queue_wait_ms` | the message fetched | the voice starting, without the download: waiting behind earlier lines and preparing playback |
| `audio_ms` | the voice starting | the line ending (played, or stopped part way) |

- Whole milliseconds, measured on the steady clock. They are durations, never clock times, so the
  server may run on another machine with a different clock.
- `fetch_ms + queue_wait_ms + download_ms` is the time from the announcement to the voice starting.
- A stage the line did not reach is left out; a line that never started has no `queue_wait_ms` or
  `audio_ms`. With nothing to report, `timing` itself is left out.
- A Rechat line's receipt leaves as the line starts, so it carries no `audio_ms`.
- The player's own line and narrator lines send no `timing`.
- The points are kept in `SpeechTiming` (`features/speech/SpeakerManager.h`) and turned into
  durations by `playbackTiming()` in `DialogueResults.cpp`.
- A server that does not know `timing` ignores it; a server that does stores what is usable and
  never refuses the report because of it.

## Needed on the server for this to work

1. Record the player's line and each NPC reply as `dialogue` context events from `dialogue/request`
   (the DLL must not send `dialogue` events).
2. Keep the link between the queued message (`message_id`) and the reply's context event.
3. Optionally, an `utterance_id` per reply in `dialogue.result`, so a reply split into several lines can
   be confirmed line by line. The DLL would then send `utterance_id` instead of, or next to, `message_id`.

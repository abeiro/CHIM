# Push-to-talk speech input

Status: first written and tested on its own branch (client commit `5f19ef5`, with the Escape key fix
`5ef7897`). On 2026-11-05 it was carried over by hand onto the current client (`bded334`), next to
the connection notice, book reads and delayed NPC registration that came after it. This integrated
version is untested: it has not been run in game, with a microphone or with a speech provider. The
evidence under "Earlier evidence" belongs to `5f19ef5` only.

Hold `[Voice] PushToTalkKey`, speak, release. The server turns the recording into text and the
text is sent to the NPC as if it had been typed. Off by default (`PushToTalkKey=0`). The server
side is described in the chevo server repository's `drivers/stt/PLAN.md`.

Scope: one physical NPC listener, chosen like a typed line. Narrators and other non-NPC characters
are not supported by push-to-talk. Open mic, voice-activity sensitivity and end-delay controls are
deferred and are not part of this design. Settings stay in `chim.ini`; there is no MCM page.

## Where the code lives

| File | Responsibility |
| --- | --- |
| `src/audio/Microphone` | Records the default Windows microphone (WASAPI shared mode, converted by Windows to 16 kHz mono 16-bit) into a WAV. No game or network code, no thread of its own |
| `src/net/ApiClient::postWav` | Blocking, cancellable `audio/wav` upload outside the JSON request queue, like `fetch()`, with its own time and answer-size limits. It fills `ApiResponse::connected` like queued requests but does not tell the connection notice |
| `src/features/speech/SpeakerManager` | The microphone hold: keeps NPC voices silent from before recording until the text is sent |
| `src/features/dialogue/PushToTalk` | Coordinates one take: key, hold, recording, upload, hand-back to the game thread |
| `src/features/dialogue/DialogueRequests` | `prepareTarget()` and `sendPlayerLine(text, target)`: the same routing and payload as a typed line, to the NPC chosen at key down. The listener is registered at once (`NpcRegistration::registerActor`), as for a typed line |
| `src/skyrim/GameEvents` | The key sink, menu, load and new-game events, and the chat callbacks. The one chat-open callback first ends a take, then runs the connection check (`ConnectionNotice::checkNow`) |
| `src/ui/ChatView` | `isVisible()` and the on-open callback; the UI knows nothing about push-to-talk |

## Settings (`chim.ini`)

| Key | Meaning |
| --- | --- |
| `[Voice] PushToTalkKey` | DirectInput code held while speaking; `0` (default) turns push-to-talk off. A value equal to `[Chat] ToggleKey`, `[Utilities] ToggleKey` or `[Npcs] ActivateKey` is refused at load (logged) and push-to-talk stays off |
| `[Voice] MaxSeconds` | Longest recording, 1 to 15 (default 15). Reaching it with the key still down discards the recording |

The client has no speech provider setting. On the server, the recogniser is an STT connector
(`stt-connector` in the edit API, stored in `core_stt_connector`) chosen by the global setting
`stt.connector_id`. The choice is install-wide, with no profile or NPC override. The default `0`
turns speech input off, and the server answers 503 until an administrator creates and chooses a
connector; installation and migration choose none. The server no longer reads an `stt` block from
`config/config.inc.php`. See "Configuration" in the server's `drivers/stt/PLAN.md`.

## One take

1. **Key down** (game thread). Ignored in menus that pause the game, the dialogue, item and console
   menus and the open chat. The listener is chosen now, exactly as for a typed line (crosshair NPC,
   else the nearest), and stored with the playthrough ID. A new key down replaces any older take.
   Speaking interrupts the NPCs: `DialogueRequests::cancelRepliesForMicrophone()` queues the existing
   `POST /api/v1/dialogue/cancel` (`reason` `"push_to_talk"`, no chat line) and raises the reply
   fence (see Half-duplex). This happens even if the take later records nothing.
2. **Hold** (push-to-talk worker). `SpeakerManager::holdForMicrophone` refuses new lines, reports
   queued lines `skipped` to the server, stops the line being spoken, waits until that line's worker
   has left it, then stops the audio thread and waits for its acknowledgement (`appliedId()`;
   `playingId()==0` alone can be a moment before a queued `play()`). The wait is at most
   `QUIET_TIMEOUT` (4 s) and happens only on the push-to-talk worker, never the game thread, so the
   speaker's own game-thread tasks keep running. If it fails the take ends: nothing is recorded.
   Recording starts only after this acknowledgement.
3. **Recording**. "CHIM: Listening..." is shown. Every 10 ms the worker asks whether to go on and
   checks, with plain Win32 (`GetForegroundWindow`), that a window of the game process is in front;
   if not, the recording is discarded. Every 100 ms it also asks the game thread (without waiting)
   whether the window lost focus (`RE::Main::gameActive`) or a blocking menu is open. Each recording
   logs the default capture device Windows chose (`microphone_device`: friendly name and endpoint ID)
   and, once the device has really started capturing, `microphone_capture_started`.
4. **Key up**: the recording ends. Shorter than 0.3 s, silent (peak below 200), at the limit, or
   failed: the player is told why and nothing is sent.
5. **Upload**. "CHIM: Transcribing..." is shown, and one more game-thread focus and menu check is
   queued (it catches an alt-tab whose key release ended the recording, and stops the upload).
   `POST /api/v1/speech/transcribe` with the WAV, unchanged, and the take's headers, up to 30 s; the
   answer is at most 64 KiB, and the text is cut to the chat's 1,000-byte line limit. Empty text is not sent. While the upload blocks, a
   scoped observer thread polls `GetForegroundWindow` every 10 ms; the first time the game is not in
   front it marks the take and stops the upload. The observer is stopped and joined when the upload
   returns and touches nothing but that upload. A take whose focus was lost during the upload is
   dropped even if focus came back before the answer, and the worker checks once more that the game
   window is in front. A failed upload shows the server's error text when it sent one; otherwise
   `connected` tells "could not be reached" from "did not answer in time".
6. **Hand-back** (game thread task). The hold is released first, then the take is checked: still the
   latest; the game window in front and `gameActive`; no pausing, dialogue, item or console menu and
   no chat open (otherwise the player is told the words were not sent); same playthrough, same NPC
   still able to listen. Then `sendPlayerLine(text, target)` sends an ordinary `dialogue.request`
   with `input_mode` `"voice"`. If the NPC is gone the player is told and nothing is sent; the line
   never goes to a different NPC.

## Listener name hint

The original CHIM prompted the recognizer with the character's name, `Dragonborn` and `Whiterun`.
To do the same for the NPC the player is speaking to, the upload carries two optional headers:

| Header | Value |
| --- | --- |
| `X-Chim-Listener-Rid` | The listener chosen at key down, as `ReferenceResolver::toRid` writes it (8 uppercase hexadecimal digits) |
| `X-Chim-Playthrough-Id` | The playthrough of that take's session (lowercase UUID) |

Both are made at upload from the take's `DialogueTarget`, frozen at key down, so a later crosshair,
load or session cannot change them. Both are
sent or neither: when the session has no valid playthrough ID, the upload has no headers and is the
same request as before. The client never sends the listener's name, recent words or history; the
server looks up the name and decides whether to use it. A runtime (`FF`) listener's rid is sent, but
the server never uses it for a name, and an NPC not registered yet (registration happens when the line
is sent) gets no name. The upload's cancellation, focus checks, take and load checks and the NPC the
line is finally sent to are unchanged. The server's rules, limits and privacy note are in "Listener
name hint" in its `drivers/stt/PLAN.md`.

## Cancellation

A take is cancelled by a new key down, a typed line, Cancel reply, opening the chat, a pausing,
dialogue, item or console menu, loss of window focus, loading a save and starting a new game.
Cancelling increases the take ID; every later step compares IDs and drops a stale take, including a
transcript already queued for the game thread. A cancel stops an upload without waiting: before the
body is sent the upload is abandoned, after it the connection is closed (`httplib::Client::stop()`).
The stop runs on the cancelling thread, often the game thread; in the pinned httplib 0.61 the socket
lock is held while connecting (the stop then only sets a flag) and afterwards only briefly to finish
the request, so the game thread does not wait on the network. The pinned httplib sends
`Expect: 100-continue` for the WAV body and waits up to about 1 second for the server's go-ahead, so
an early cancel can take about 1 second plus the connect time to end the upload; that wait is on the
push-to-talk worker, not the game thread. The server's provider call may still finish; its answer is
dropped. There are no automatic retries.

**Lost key release.** If the release never arrives (alt-tab), focus loss cancels the take; if it is
missed too, reaching `MaxSeconds` discards the recording rather than sending words the player may
not have meant to send.

## Half-duplex: NPC voices stay silent while recording

- `SpeakerManager::speak()` checks for a stop or hold after the download, before the begin task,
  before BFA and `play()`, and on every tick. A line downloaded across a hold never makes a sound.
- `DialogueResults` stamps every line with `SpeakerManager::microphoneEpoch()` when its message is
  announced. The epoch changes when a hold starts and when it ends, so a reply announced before or
  during a hold is reported `skipped`, even when its fetch finishes after the hold.
- The epoch alone cannot stop a reply the server finishes after the hold ends (for example after a
  silent or failed take). Key down therefore cancels the player's undelivered replies on the server
  (`dialogue.cancel`, which also makes an in-progress reply fail its `complete()`), and raises a
  reply fence in `DialogueResults`: while it is up every fetched dialogue result is dropped and NPC
  replies are reported `skipped`. The cancel travels in the `ApiClient` queue ahead of every later
  fetch, so once its 200 arrives no fetch can return a cancelled reply and the fence drops. If the
  cancel fails or is not queued, the fence stays up (fail closed) until the server confirms a later
  cancel or accepts (202) the next player line, typed or voiced; the server cancels older
  undelivered player replies before it answers 202.
- The hold has an owner (the take ID). A release by a stale take never ends a newer take's hold.
- Nothing writes to faces, resets mouths or changes voice volume for push-to-talk.

## Threads

- Game thread: key, menu and load events, `cancel()`, the hand-back task and notifications.
- Push-to-talk worker (one thread for the process): the hold wait, WASAPI capture, the upload. At most
  one take waits for it; COM is initialised for each recording on this thread.
- The worker reaches the game thread only through SKSE tasks it does not wait for.

## Logs

`push_to_talk_*` and `speech_hold_*` lines record take IDs, durations, peak level, HTTP status and the
transcript's length. Audio and the transcript's words are never logged.

## Known limits

- After a cancel that failed (server unreachable, 409 for an inactive playthrough, full queue), every
  dialogue result is dropped until the next accepted player line or confirmed cancel, including NPC
  lines the server sends on its own. Nothing retries the cancel.
- Busy server (deliberate limit). A new key down replaces the current take on the client, but
  closing the upload does not reliably abort the server's provider call (PHP notices a closed client
  only when it writes, and the route does not poll the connection while cURL runs). The server allows
  one transcription at a time, so an immediate new take or retry may get 429 until the earlier
  provider call finishes or reaches its time limit (at most 20 seconds). The player is told the take
  failed; nothing retries. See "Limitations" in the server's `drivers/stt/PLAN.md`.
- `dialogue.cancel` covers the player's scopes only (`player`, `user_input`); replies of other scopes
  are not cancelled on the server and are only held back by the epoch while the hold lasts.
- Any menu that opens and pauses the game ends a take, so reading a book while holding the key ends it.

## Earlier evidence (commit `5f19ef5` only)

This was gathered before the integration and does not cover the current code. It was not a full
acceptance pass: the strict result was INCONCLUSIVE because coverage of the native guards was
incomplete. It also predates the server's STT connector and `stt.connector_id`: the server then took
its recogniser from its install configuration, so it says nothing about the connector selection
described above.

- x64 Release build of the DLL.
- Native Skyrim 1.6.1170 with a local Whisper endpoint: the default physical microphone recorded
  synthetic speech played aloud from the speakers (acoustic capture, not a human voice). Two test
  phrases were recognised verbatim and reached the chosen NPC with `input_mode` `voice`.
- Interruption: a playing reply was cut off by the next key down, capture started after the stop,
  and the following reply played to completion.
- A 100 ms key hold was discarded, and opening the Escape menu cancelled a take with no transcript.

## Still to verify

For this integrated version, everything above, plus:

- The composed chat-open callback: opening the chat during capture and during upload ends the take
  and still runs the connection check; Escape closes the chat and gives focus back.
- Push-to-talk next to the connection notice (server down and back), book reads and delayed NPC
  registration, including speaking to an NPC that was not registered yet.
- The listener name hint in the game: a placed listener's upload gets that NPC's name in the
  provider hint; a runtime (`FF`) listener's upload gets the configured vocabulary only; a take made
  obsolete by a load or a newer take is rejected and its text is never sent. An upload already at
  the provider cannot be recalled; only its result is dropped.

Not verified before or since:

- Focus loss (`GetForegroundWindow`, `gameActive`): alt-tab while held and during transcription,
  including returning before the reply.
- Typed line, save load or new game during transcription.
- Device unplug, other device formats, and a denied microphone privacy setting.
- The failure path of the key-down `dialogue.cancel` (fence kept until the next accepted line), late
  replies after a silent or failed take, and cancellation latency of a slow upload.
- Recognition quality with human speakers.
- Visual lip sync of voiced replies.
- A paid or commercial STT provider.
- The busy-server limit above (429 for up to 20 seconds).

# S7: native voiced NPC replies

A chat (or HUD) reply whose `GET /api/v1/dialogue/turns/{turn_id}` body carries
`reply.speech` is shown as text and spoken by the target NPC through the
GameVoice's memory-backed XAudio2 source. Text-only replies (no `speech`) keep the S5/S6 behavior.

## Flow

1. **Request worker** (`RequestHandler::handleTurnReply`) validates the turn as
   before, then `reply.speech`: `speech_` + 32 lowercase hex, `audio_path` equal
   to `/api/v1/dialogue/speeches/{speech_id}/audio`, 64 lowercase hex SHA-256,
   46 B-16 MiB, `content_type` `audio/wav`. A voiced turn must also carry the
   notification's `client_id`, an integer `load_generation` in 0..2^32-1 (0 is
   a valid generation), and a null `speech_delivery`; any failure rejects the
   reply (fail closed). A speech ID already accepted by this process is
   rejected before anything is presented. The plugin always installs its
   `VoicePlayer`, even when the voice worker failed to start; dispatch then
   reports `not_spoken` (`playback_failed`) at once, so a voiced reply never
   ends as a silent text-only success. A handler without any voice player
   rejects a voiced reply without presenting it.
2. The text is presented once through `presentVoicedTurn`, which uses
   `GameContext::claimVoicedPresentation`: the same one-time cut-off as
   `claimPresentation` (the active turn is consumed), and the turn becomes the
   single *voice turn*. It stays current until a context change, connection
   change, newer `beginTurn`, `cancelTurn` at or above it, or `endVoice`.
   `claimPresentation` itself is unchanged.
3. The job is dispatched to `VoicePlayer` (one worker, at most one active voice,
   queue of 2) without waiting when the text was presented or its presentation
   is unknown (the start task then re-checks the voiced claim itself). The
   presentation outcome is reported as before.
   When `presentVoicedTurn` truthfully refuses (no voiced claim happened),
   `VoicePlayer::refuse` posts exactly one `not_spoken` for the speech with the
   turn's original fences, and the audio is never downloaded, queued or played;
   no active or queued voice is touched. The presentation reason maps to:
   `TARGET_UNAVAILABLE`/`TARGET_CHANGED` -> `target_unavailable`,
   `CONTEXT_CHANGED` -> `context_changed`, `CANCELLED`/`TURN_SUPERSEDED` ->
   `cancelled`, everything else (`EXPIRED`, `PRESENT_BUSY`, `PRESENT_TIMEOUT`,
   `INTERNAL_ERROR`, `GAME_NOT_READY`) -> `playback_failed`. An expiry is
   reported as a local failure, not as a cancellation, because nobody asked to
   stop. The speech ID is remembered like a dispatched one, so a repeated
   notification neither plays nor reports a second outcome. Malformed speech,
   a wrong owner, an existing `speech_delivery` and an already-seen speech ID
   are still rejected without any report. A turn that is not `ready`, or that
   has already expired locally before presentation is attempted, is rejected
   before the speech is validated and gets only its text `not_presented`.
   A non-ready turn is already terminal on the server; a locally expired turn
   is at its deadline. The chat settles from that server state on its next poll.
   **Exceptional request-worker delay**: a refusal, and a dispatch that cannot
   queue (queue full, worker never started), post their `not_spoken` on the
   request worker before the text presentation report: at most 3 attempts
   within 7 s (1.5 s while stopping). This only delays that worker's later
   turns and reports; the game thread, UI and WebSocket receive are never
   blocked. No extra worker or queue is used, so the report is not lost to a
   second hand-off.
4. **Voice worker**: downloads only the exact route from the configured API base
   (no redirects; the declared size is enforced by `payload_max_length` and by
   the receiver before the buffer grows; `Content-Type` and `Content-Length` are
   checked), verifies size, SHA-256 (portable implementation) and the WAV
   contract, then writes `Data/Sound/CHIM4/<speech_id>.wav` (temporary file +
   rename). The WAV contract is strict: RIFF/WAVE PCM (format 1), 16-bit,
   **mono only**, 8000-48000 Hz, at most 16 MiB and at most 120 s. The length
   limit is compared exactly in frames (`frames <= 120 * rate`), so a file one
   frame over 120 s is rejected even though its duration rounds to 120000 ms;
   the stored duration is rounded up to whole milliseconds. Stereo remains rejected;
   the actor-positioned source accepts mono PCM only. The verified bytes are
   retained for every audio job, including narration and mixed-role audio.
5. **Game thread**: the start task first validates and claims the incoming
   ticket and only then touches the active voice. A start task for the ticket
   that is already active is a no-op; one for an older ticket (lower dispatch
   sequence than the active one) is settled `cancelled` without touching the
   active voice; one whose ticket was cancelled or settled by the worker never
   plays (`claimStart`). After the claim it re-checks the fences, chat
   ownership and the target (same provenance, alive, enabled, 3D loaded, same
   cell, within reach); only then is an older active voice stopped. It builds
   sound from the verified PCM span in memory, using Windows XAudio2 2.9.
   It does not ask Skyrim's launch resource index to discover a new loose WAV.
   The process-lifetime GameVoice owns one mastering voice and at most one source
   voice. X3DAudio positions it relative to the player using maintained CHIM's
   100-unit coordinate scaling and distance curve; the dialogue category volume
   is read on the game thread. All source operations run there too. Its only
   active audio-thread callback stores an atomic error code.
   Cancellation, settlement and the full fence are checked before Start and
   after optional BFA preparation. An immediate state check catches a change
   racing Start. No context or chat lock spans an audio call.
6. The existing worker schedules one game-thread check every 50 ms (at most one
   outstanding, none while idle). It revalidates the fences and reads XAudio2's
   queued-buffer count, processed sample count and callback error. Actor position
   and dialogue volume follow that same poll. A worker-forced ending is stopped
   by the next check or ending task. DestroyVoice synchronizes audio reads and
   callbacks before the source's WAV bytes or callback can be freed. This bounded
   source cleanup can briefly wait for the audio processor; no new worker is added.
7. Every menu that closes the chat panel (`CHAT_BLOCKING_MENUS`: Main Menu,
   Loading Menu, Console, inventory/magic/map/journal/dialogue menus and so on;
   the panel's own PrismaUI focus menu is not in the list) also stops any active
   voice, chat or not: at once when the menu opens and on every state check.
   Main Menu and Loading Menu report `context_changed`, the others `cancelled`.
   The panel's input-focus lifecycle is unchanged.
8. The worker posts `POST /api/v1/dialogue/speechdelivery` with the job's
   original client, instance, context, load generation and turn revision; the
   same bytes at most 3 times; the acknowledgement must echo speech, turn,
   status and reason. The cache file is then removed.

## Spoken versus not spoken

`spoken` requires every validated PCM frame to have been processed, an empty
source queue, no reported source error, no cancellation or fence failure, and
no expired deadline. A partial empty queue fails even when it falls within the
portable classifier's older polling tolerance. Wall time only bounds startup
(3 seconds) and playback (the turn deadline or duration plus 5 seconds).

The single submitted buffer omits END_OF_STREAM so SamplesPlayed remains
available after it drains. This preserves proof for short clips that finish
between polls. Processed duration is rounded up like the validated WAV length,
including a clip shorter than a millisecond. BFA uses the same sample clock.
The source is destroyed before its last ticket reference releases the capture
reservation. Failure to confirm cleanup continues to disable automatic capture.

Processed samples are backend evidence, not proof that the user heard sound.
Endpoint selection, operating-system volume and the game mix still need a human test.

| Situation | reason |
| --- | --- |
| Chat Cancel/close, server cancel, newer turn, replaced voice, blocking menu (other than Main/Loading) | `cancelled` |
| Load, Main Menu/loading screen, cell change, disconnect | `context_changed` |
| Target dead, disabled, unloaded, out of reach, provenance changed | `target_unavailable` |
| HTTP failure, wrong status/type/length, redirect, deadline | `download_failed` |
| Size, SHA-256 or WAV format mismatch (incl. stereo) | `invalid_audio` |
| Audio initialization/source error, no playback within 3 s, incomplete drained buffer, deadline or duration + 5 s exceeded, game thread unresponsive, cache write failure, voice worker not running | `playback_failed` |
| Worker stop | `shutdown` |

A cancellation always wins over a later completion (`VoiceTicket::finish`). If
the game thread does not settle a cancelled voice within 2 s, the worker settles
it as `not_spoken`; the next game-thread check stops the handle, so a playing
handle is never orphaned. A start task that runs after cancellation never plays.

## Chat panel

The UI contract is unchanged. A voiced reply adds the transcript line and keeps
the panel in `sending` with `canCancel` true, message `Preparing voice...` and
then `Speaking...` once playback is observed. Send stays disabled until the
local playback settled and the chat worker finished. The chat worker settles a
`ready` voiced turn only with a `speech_delivery` (`spoken`/`not_spoken`) whose
`speech_id` and `turn_id` match the turn, whatever its text presentation (null
when the presentation report was lost or unknown, `presented` or
`not_presented`); the presentation alone never settles it, and a delivery for
another speech or turn makes the poll a mismatch that is ignored. The poll is a
read-only GET and never plays anything. A worker result that arrives while the
voice is still live does not change the panel. Cancel or close stops the handle at once; late voice
callbacks never touch a closed or reopened panel. The native turn TTL bound is
now 180 s and is only shortened by `expires_in_ms`.

## Snapshot voice type

The dialogue snapshot's `target` gains an optional `voice_type`: the base NPC's
`TESNPC::voiceType->GetFormEditorID()`, read only on the game thread
during capture and copied as text. It is sent only when it is 1-128 ASCII
letters, digits or underscores; otherwise (no voice type, empty or unusual
editor ID) the field is omitted, so the snapshot is byte-for-byte the S6 form.
`target.sex` is unchanged. The DLL makes no voice or provider choice; the
server maps an explicitly configured `voice_type` first and otherwise falls
back to its configured male/female voice.

## Cache

Only `Data/Sound/CHIM4/speech_<32 hex>.wav` (and `.wav.tmp`) files are written
or removed. At worker start, leftovers with exactly those names (at most 256
directory entries visited) are removed; files another reader still holds are
retried later (at most 16 remembered). Other files are never touched.

## Mouth animation (optional, Better Facial Animations)

`src/features/voice/FacialAnimation.{h,cpp}` hands eligible lines to the
Better Facial Animations (BFA) provider API. `BFA_API.h` is the provider's
freely redistributable header, copied unmodified from CHIM `origin/main`
`e0deb10` (version 1, unreleased and changed in place). Only that public API is
used: CHIM's legacy phoneme, `voiceTimer` and face-reset fallback is not ported,
and nothing here writes face data. `GameVoice` still owns the audio, fences and
receipts.

- **Eligibility.** Only a job with `spokenAllDialogue` (exact all-dialogue
  audio) is animated. Plain and text-only narration (`narration_text_v1`) audio
  is the dialogue projection and is eligible. Voiced narration
  (`narration_voice_v1`) is eligible only when every role in that audio is
  dialogue (a progressive line is judged on its own roles). Voiced narration
  audio that mixes in any other role still plays, without animation.
- **Audio bytes.** After the size, SHA-256 and WAV checks and the cache write,
  the worker moves every verified body (at most 16 MiB) into the ticket.
  The game-thread start task takes those bytes first; its source voice retains
  them through synchronized destruction. Only eligible dialogue is passed to BFA.
  The worker also drops any bytes left when `process()` returns.
- **Discovery.** On the first eligible start, the game thread looks up
  `BetterFacialAnimations.dll` and its `BFA_QueryInterface(1)` export. It
  accepts the interface only when the version is 1, `size` equals this build's
  `sizeof(BFA_Interface)` and every function pointer is set. It then registers
  one process-lifetime listener. If BFA is absent or incompatible, or the
  listener is refused, the line is not animated, and a later line tries again.
  A refusal that still returned a listener ID unregisters exactly that ID.
  VR is not checked here; BFA reports it as `UnsupportedRuntime`.
- **Prepare.** Prepare runs on the game thread after the cancellation and
  fence checks and actor resolve, just before XAudio2 `Start()`. Because Prepare may
  take time, the same cancellation, ended and fence checks run again after it
  and immediately before XAudio2 `Start()`; a refusal stops the unplayed sound, ends
  the prepared line and settles the ticket with the same reason. The line is segment 0 of a new
  utterance for the resolved actor, with neutral emotion. BFA copies the bytes;
  the original stays alive for XAudio2 until source destruction. A rejected intake
  is ended at once. An accepted or pending result is not treated as animation.
- **Clock.** BFA Start runs on the first poll that sees processed samples and
  a nonempty source queue, at the observed sample offset. Later polls use Seek
  with SamplesPlayed / sampleRate, capped at the validated length. It is the
  device processing clock, not elapsed time since the first poll. A clip already
  finished between polls is settled without starting a late animation. Calls
  stop once a terminal event retires the handle. Seek is only
  called after `Start` returned OK, pending or no-change. A `Start` that returns
  anything else or throws ends that line at once (`Stop`, then `EndUtterance`,
  `kAborted`); the voice plays on without animation and BFA is not called
  again for it. `voice_face_clock` logs the `Start` result either way.
- **Events.** BFA's event thread only copies an event into a process-lifetime
  slot when it matches the one watched line: utterance, segment 0, actor and
  handle. It makes no game, log or BFA call. Only `kStarted` is logged as
  animation (`voice_face_started`). Terminal events seen while the line plays
  are logged as `voice_face_released`. When both arrive between two checks,
  both lines are logged, started first. When a line ends it is unwatched, and a
  newer line watches a new utterance, so a late event never affects a newer
  voice.
- **Cleanup.** Every path that releases the active voice calls `Stop` and then
  `EndUtterance` for that exact handle and utterance, once, so BFA hands the
  face back. Those paths are natural completion (`kCompleted`), cancellation,
  menu, load or context change, replacement by a newer voice, a worker-forced
  settle, a failed state check and an exception cleanup (`kAborted`). A start
  that fails after Prepare ends the line the same way. Each progressive line is
  its own utterance, so the face is handed back between lines.
- **Independence.** BFA calls and their log lines never throw into the voice
  code. `BFA_API.h` makes no no-throw promise, so each Prepare, Start, Seek,
  Stop and EndUtterance call is contained; a failed `Stop` still leads to
  `EndUtterance`. A BFA absence, decline or failure never changes playback, `spoken`,
  `not_spoken`, the deadline, output or capture holds, or report delivery.

## Native acceptance still required

- Audible speech on the user's default Windows output device, dialogue/master
  volume response, actor-relative direction and distance, and BFA timing/hand-back.
- Cancellation, menus, load changes and delayed game-thread polls during real playback.
- Audio-device removal/replacement: the process-lifetime endpoint is not recreated
  automatically after a device loss. Restart Skyrim after changing the output device.
- XAudio2 follows maintained CHIM's memory-playback approach (`Plugin/AudioManager.cpp`
  at CHIM main `e0deb10e7169fbaae95dea3f17af268c23cad608`). GameVoice's existing
  ownership, bounded jobs and cancellation rules remain local to CHIM_4. Skyrim
  reverb/occlusion and engine audio routing are not reproduced by this source.

## Known residual limits

- Rare SKSE `AddTask` failure: a start task that cannot be scheduled settles
  the voice `not_spoken` and reports it. If an `ended` task cannot be scheduled,
  the panel can stay in "Speaking" or "Preparing voice" with Send disabled
  until the user cancels or closes it, or a context change closes it. Its
  server poll does not clear this local state. The game-side voice turn is
  cleared by a newer turn or a context change; the worker still reports the
  actual speech outcome.
- A download that stalls inside one HTTP read notices a cancellation only when
  that read returns or times out (the read timeout is bounded by the 30 s
  download budget and the turn deadline), so a cancelled voice can take up to
  that long to be reported.

## Validation (offline)

External probes compile the current sources against loopback mocks (nothing
committed): the focused voice probe (metadata, WAV contract, SHA-256 vectors,
classification incl. the 150 ms / half-duration tolerance, ticket and context
rules, `VoicePlayer` end to end with a mock engine, and `ChatWorker` voiced
settlement with null/`not_presented`/`presented` presentation, wrong speech or
turn ID and no delivery, and `RequestHandler` known-refusal reporting with
reason mapping and duplicate suppression), plus the S6 client-safety and native-chat
regressions. The probe's `--hash-file <path>` prints the production
`sha256Hex` of a file for cross-checking provider WAVs. The game-thread start
and fence code needs the engine and is covered by review only.

The 28 October human run established download/validation but failed playback
after about 100 ms, with no voice_playing event. The memory-playback correction
has x64 build and 22 offline parser/ticket/classifier/capture checks; it has no
heard-audio or visual proof yet. No test has shown BFA
discovery, Prepare/Start/Seek/Stop/EndUtterance, event delivery, sync quality
or face hand-back in Skyrim AE 1.6.1170 with BFA installed. No probe covers
`FacialAnimation`, because it needs the game and BFA.

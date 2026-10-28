# S7: native voiced NPC replies

A chat (or HUD) reply whose `GET /api/v1/dialogue/turns/{turn_id}` body carries
`reply.speech` is shown as text and spoken by the target NPC through the
engine's own audio. Text-only replies (no `speech`) keep the S5/S6 behavior.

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
   the stored duration is rounded up to whole milliseconds. Stereo is rejected:
   public usage notes for the file API indicate stereo files play as 2D sound,
   and CHIM does not claim spatial stereo.
5. **Game thread**: the start task first validates and claims the incoming
   ticket and only then touches the active voice. A start task for the ticket
   that is already active is a no-op; one for an older ticket (lower dispatch
   sequence than the active one) is settled `cancelled` without touching the
   active voice; one whose ticket was cancelled or settled by the worker never
   plays (`claimStart`). After the claim it re-checks the fences, chat
   ownership and the target (same provenance, alive, enabled, 3D loaded, same
   cell, within reach); only then is an older active voice stopped. It builds
   the sound with `BSAudioManager::BuildSoundDataFromFile` from
   `BSResource::ID::GenerateFromPath("Sound\\CHIM4\\<speech_id>.wav")`, sets the
   position and follows the target's 3D root, re-checks cancellation,
   settlement and the full fence (`voiceFenceFailure`: context, connection,
   turn, chat ownership, menus, target) immediately before `Play()`, because a
   disconnect, newer turn or cancel can change `GameContext` while the sound is
   built. Right after `Play()` it runs one state check at once, so a change that
   raced `Play()` stops the handle before the regular 50 ms check. No
   `GameContext` or chat lock is held across an engine call. The handle exists
   only on the game thread.
6. While active, the voice worker schedules one state check every 50 ms (at most
   one outstanding, none while idle). Each check re-validates everything above
   and then reads `IsValid()`/`IsPlaying()` (`chim::classifyVoice`). A voice
   the worker settled on its own (forced, after the game thread did not respond)
   is stopped by the next check, and also by the game-thread `ended` task, so
   its handle is never orphaned.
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

`IsPlaying()` going from true to false cannot by itself tell a natural end from
an external early stop, and the engine may invalidate the handle when a sound
ends. `spoken` therefore needs all of:

- `IsPlaying()` was observed true by a game-thread check (`IsValid()` before
  that is required; an invalid handle before playback was ever observed fails
  closed);
- a later check sees it no longer playing, either stopped or with an
  invalidated handle;
- no cancellation was requested, no fence failed and CHIM never stopped it;
- **duration plausibility**: the playback proven by the checks, measured from
  the *first* to the *latest* check that observed it playing, plus a polling
  tolerance, is at least the validated file duration. The tolerance is
  `min(150 ms, duration / 2)` (`VOICE_COMPLETION_TOLERANCE`): the proven span
  underestimates the real playback by at most one check gap at each end (50 ms
  polls, each run on the game thread's next frame), so 150 ms is two check gaps
  plus 50 ms of scheduling slack. The half-duration cap means a single observed
  check (span 0) never stands for a whole clip, however short; very short clips
  therefore mostly read as a conservative `not_spoken`. Time before playback
  was first observed (a delayed start) is never counted. A long frame stall
  near the start or end shortens the proven span and fails closed as
  `not_spoken`; that is accepted.
- the playback deadline and duration + 5 s are not exceeded.

Never observed, an early stop (proven span shorter than duration minus the
tolerance), a cancellation or any stop by CHIM is `not_spoken`. An external
engine stop at the very end of the file (within the tolerance, at most 150 ms)
is inherently indistinguishable from a natural end and counts as `spoken`; that
is the bounded ambiguity this design accepts. `spoken` is never inferred from
elapsed time alone: it still requires the observed playing-to-stopped
transition.

| Situation | reason |
| --- | --- |
| Chat Cancel/close, server cancel, newer turn, replaced voice, blocking menu (other than Main/Loading) | `cancelled` |
| Load, Main Menu/loading screen, cell change, disconnect | `context_changed` |
| Target dead, disabled, unloaded, out of reach, provenance changed | `target_unavailable` |
| HTTP failure, wrong status/type/length, redirect, deadline | `download_failed` |
| Size, SHA-256 or WAV format mismatch (incl. stereo) | `invalid_audio` |
| Invalid handle before playback, no playback within 3 s, stopped earlier than duration - tolerance, deadline or duration + 5 s exceeded, game thread unresponsive, cache write failure, voice worker not running | `playback_failed` |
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
`TESNPC::GetObjectVoiceType()->GetFormEditorID()`, read only on the game thread
during capture and copied as text. It is sent only when it is 1-128 ASCII
letters, digits or underscores; otherwise (no voice type, empty or unusual
editor ID) the field is omitted, so the snapshot is byte-for-byte the S6 form.
`target.sex` is unchanged. The DLL makes no voice or provider choice; the
server maps an explicitly configured `voice_type` first and otherwise falls
back to its configured male/female voice.

## Cache

Only `Data/Sound/CHIM4/speech_<32 hex>.wav` (and `.wav.tmp`) files are written
or removed. At worker start, leftovers with exactly those names (at most 256
directory entries visited) are removed; files the engine still holds are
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
  the worker moves an eligible body (at most 16 MiB) into the ticket instead of
  freeing it. Any other body is freed as before. The game-thread start task
  takes those bytes first, so every path releases them. The worker also drops
  any bytes left when `process()` returns.
- **Discovery.** On the first eligible start, the game thread looks up
  `BetterFacialAnimations.dll` and its `BFA_QueryInterface(1)` export. It
  accepts the interface only when the version is 1, `size` equals this build's
  `sizeof(BFA_Interface)` and every function pointer is set. It then registers
  one process-lifetime listener. If BFA is absent or incompatible, or the
  listener is refused, the line is not animated, and a later line tries again.
  A refusal that still returned a listener ID unregisters exactly that ID.
  VR is not checked here; BFA reports it as `UnsupportedRuntime`.
- **Prepare.** Prepare runs on the game thread after the cancellation and
  fence checks and actor resolve, just before `Play()`. Because Prepare may
  take time, the same cancellation, ended and fence checks run again after it
  and immediately before `Play()`; a refusal stops the unplayed sound, ends
  the prepared line and settles the ticket with the same reason. The line is segment 0 of a new
  utterance for the resolved actor, with neutral emotion. The bytes are freed
  right after Prepare returns, because BFA copies them. A rejected intake is
  ended at once. An accepted or pending result is not treated as animation.
- **Clock.** `Start` runs when `IsPlaying()` is first observed, at offset 0.
  Every later state check while the voice plays calls `Seek`, so it follows the
  existing 50 ms poll. Both use the time since that first observation, capped
  at the file's duration. CHIM_4 has no audio-device clock, so this estimate
  trails the true position by up to one check interval plus the engine's start
  delay. Calls stop once a terminal event retired the handle. `Seek` is only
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

## Engine unknowns (not verified in game)

- Whether `GenerateFromPath` expects a path relative to `Data\` (assumed:
  `Sound\CHIM4\...`) and whether loose files created at runtime are found.
- Flags `0x1A` with priority 128. These follow publicly documented usage of
  `BuildSoundDataFromFile` (the AudioUtil README,
  <https://github.com/crajjjj/AudioUtil>, documents file playback with flags
  `0x1A` and priority 128); the API itself is the CommonLibSSE-NG
  `RE::BSAudioManager` (<https://ng.commonlib.dev/classRE_1_1BSAudioManager.html>).
  No external implementation source was read. Whether a mono file sound is
  3D-positioned and attenuated, and whether `SetObjectToFollow` keeps it on the
  NPC as it moves, is not verified.
- Whether the handle stays `IsValid()` after natural completion. Either way
  completion is decided by the observed transition plus duration plausibility
  (above), not by validity alone.
- Whether `IsPlaying()` is true on the first check after `Play()` while the file
  is still loading (a 3 s startup window is allowed), whether it turns true
  before audio is audible, and whether playback runs in real time (time scale,
  pausing) so that the 150 ms polling tolerance holds.
- Whether `Stop()` releases the file in time for its removal (retried later).
- Whether SKSE tasks keep running while a blocking menu pauses the game (the
  menu-open event stops the voice directly in either case).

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

No Skyrim run, audio capture or pixel proof exists. Engine playback is
unproven. BFA mouth animation exists in source only. No test has shown BFA
discovery, Prepare/Start/Seek/Stop/EndUtterance, event delivery, sync quality
or face hand-back in Skyrim AE 1.6.1170 with BFA installed. No probe covers
`FacialAnimation`, because it needs the game and BFA.

# Browser speech addon contract

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/addons/pmstt/index.html`, its `PlayerSays.php` handler, and the
reference from `ui/stt_connectors.php`. A source reference does not establish
visible navigation: the existing ledger records the speech link as hidden or
commented.

The page uses browser recognition, accumulates final transcript fragments, and
sends an encoded GET after a selectable quiet period (one second by default).
The handler writes a legacy response queue entry whose action asks the game to
impersonate the player. An HTTP success is therefore not acknowledgment that the
game received or spoke the text.

Five pinned-source/extracted-script checks passed with fake recognition, timers
and fetch: interim-only text does not send; final text waits one second and uses
an encoded GET; pending text still sends after Stop; successive final fragments
concatenate without a separator and reset the timer; the handler targets the
legacy game impersonation queue. The Stop observation is bounded to the pending
timer, not a claim about every browser's recognition callbacks.

Native `api/v1/speech/transcribe.php` accepts a bounded WAV and returns text only.
The client then submits a normal dialogue request. Native
`api/v1/dialogue/request.php` requires the active playthrough and the client's
load session UUID. Neither route supplies this addon's browser-to-game command
handoff. The STT connector editor and speech transcription are not parity proof.

The pending user decision is explicit unsupported-addon status versus a separate
runtime-owner plan for session binding, recipient selection, cancellation after
Stop/load, request correlation, delivery acknowledgment and recovery. No browser
game command, invented session identity, legacy queue write or microphone capture
is added while that decision is pending.

Evidence: external `chevo-web-browser-speech-contract/results.json`, including
pinned SHA-256 hashes of all three donor files. No source handler was executed;
no browser, microphone, provider, game or production service was used. Native
contracts were inspected in current source. Independent review remains open.

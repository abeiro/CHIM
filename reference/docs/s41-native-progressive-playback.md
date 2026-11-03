# S41: Native progressive playback

Built and reviewed with Codex on 23 October 2026. No Skyrim launch or deployment.

## What changed

The native client can receive S40 speech a line at a time. It validates and downloads each WAV, presents the line through the existing game-thread adapter, and waits for both local playback completion and the server's matching receipt before advancing. The chat stays owned until generation and every line finish.

`[Chat] ProgressiveVoice=1` in `chim.ini` explicitly requests `speech_mode: segments_v1`. The default is **0**. Enable it only after the S40 server and migration are deployed together. Existing single-file speech remains supported and uses the same request shape as before. No UI styles or layouts changed.

## Four build batches

- [x] **1 — Opt-in and protocol.** Validate the request mode, instance/client/context/load/turn fences, target provenance, immutable ordered prefix, unique speech IDs, exact local audio paths, WAV hashes and bounds. At most eight lines and 400 UTF-8 characters. Later responses cannot replace earlier lines or switch the speaker.
- [x] **2 — Playback.** Reuse VoicePlayer and GameVoice. Each line uses the existing game-thread target/deadline checks. Successful intermediate audio retains the voice turn. A separate control-only completion ends the sequence; it cannot start audio and is not another speech receipt. Prisma retains its current style and appends each line through its existing renderer.
- [x] **3 — Failure and reconciliation.** Duplicate hints cannot restart a sequence. The local ticket and durable server receipt must agree before the next audio download. The existing bounded receipt retries reuse the original fences. Lost acknowledgements can be reconciled by retrieval, but missing receipts never authorize replay. Reconnect/load changes invalidate the old turn; a process restart creates a new instance, so old playback is not resumed. Cancellation, malformed output, failed playback and unknown/throwing presentation fail closed. The server cancellation is attempted with the original fences.
- [x] **4 — Offline validation and Codex review.** Release DLL and CLI build, adversarial native-worker probes, real isolated PHP/PostgreSQL integration, legacy compatibility, existing action regressions and preservation checks completed below.

## Scheduling and ownership

RequestHandler owns one progressive sequence on its existing worker. Capture starts following an opted-in turn; line notifications are hints. Bounded polling runs only while that turn is live (250 ms minimum between idle polls), so a missed hint does not strand it. It retrieves the turn and ordered list; no new JEV, LLM or TTS calls run in the DLL. Existing query/action work remains on the same worker and may delay a poll while its own bounded operation completes.

VoicePlayer still owns download, SHA-256/WAV validation, cache files and speech receipts. GameVoice still owns engine handles and observation on the game thread. The coordinator never infers `spoken` from elapsed time or a GET. The final sequence-control ticket has an explicit result separate from audio playback evidence and is refused by `claimStart()`.

The local playback ledger is process-local. This stage deliberately cancels old-context work rather than resuming it after reconnect or crash. A missing receipt may mean the user heard audio; do not replay it automatically.

## Verification

Evidence: `D:/build/chim4-native-progressive-voice/`. Scratch probes are outside the repository.

| Check | Verified result |
|---|---|
| Windows x64 Release build | `chim.dll`, `chim_probe.exe` and shared library build successfully; final product build has no compiler warning/error entries |
| Adversarial native-worker HTTP probe | **86 passed, 0 failed**: ordering, duplicate hints, early playback before generation completion, lost/unacknowledged receipts, immutable prefix, hash/path rejection, duplicate/oversized lists, unexpected receipts, server failure, playback failure, reconnect/load fences and a throwing presentation |
| Configuration/context checks | **14 passed, 0 failed**: default off, explicit 0/1, invalid values, one-time legacy claim, explicit continuation, cancellation/reconnect and control-only completion |
| Real S40 server integration | **12 passed, 0 failed** through compiled ChatWorker, RequestHandler and VoicePlayer against disposable PHP/PostgreSQL; both segmented and legacy voiced replies finish |
| Fixture/database checks | **4 passed, 0 failed**, including two durable spoken receipts for the native segmented turn |
| Existing S38 action/CLI regression | **85 passed, 0 failed** against the newly built library and CLI |
| Preservation | All **97 files** in the original `D:/wt/chim4-native-actions` baseline remain byte-identical; no installed code, settings, keys or data modified |

The integration uses synthetic model/TTS peers and simulated game capture/audio observations. It validates generated WAVs and real server receipts; it does **not** prove Skyrim sound playback, subtitles, spatial audio, focus handling or human-perceived latency. No current paid provider call was needed for this stage.

Two completion assertions initially failed because a control ending was treated as an ordinary unplayed audio ticket; that was fixed and the full probe rerun. The real-server scratch fixture also needed its postcheck table name corrected and its legacy reply notification forwarded; final runs above pass. These fixture corrections did not alter the server.

## Coding standards check

Codex reviewed the changes directly; no independent agent or Opus review is claimed. Checked method/purpose comments, camelCase and same-line braces, existing ownership boundaries, bounded work/queues, original-fence receipts, exception cleanup, game-thread affinity and resource lifetime. Existing files were extended without moving them or adding a second playback engine. Unrelated historical style/architecture gaps were preserved.

## Remaining gates

- [x] Deploy S40 server/migration and this client with backup and preservation verification; installed opt-in enabled after offline pairing verification (23 October 2026).
- [ ] Human Skyrim check: two or more spoken lines, chat text order, sound at the NPC, cancellation/menu/load interruptions, reconnect and perceived latency.
- [ ] Verify real engine observations and UI state under Skyrim scheduling. Offline fixtures cannot establish these.

Source: `CHIM_4`, branch `codex/native-progressive-voice`, `D:/wt/chim4-native-progressive-voice`. Server reference: `ChimServer`, branch `codex/progressive-voice`, unchanged. Local work remains uncommitted; no push, PR or deployment.

## Paired deployment — 23 October 2026

The preceding build-only statements describe the original checkpoint. S40 and S41 are now installed. No product source changed during deployment.

- Installed `chim.dll` and 13 matching Prisma assets in `C:/Modlists/Skyrim AE/mods/CHIM_4 Notification Test`. DLL SHA-256: `E269E43787C68FE0F9CD25B3E864682E5EBDD364CFE97D728C5FFEB85BCADE54`.
- Preserved the existing INI text and added `[Chat] ProgressiveVoice=1`. Source default stays 0. Previous mod files are backed up in `D:/build/chim4-progressive-deploy/native-backup`.
- Installed server code plus its required earlier dependencies and S40 migration. Both schema checks match; seven existing components run; 12 HTTP routes pass; runtime-role checks pass.
- Repeated 86 native safeguards and 14 configuration/context checks: all pass. Compiled native workers against a disposable copy of the installed server passed 12 checks plus four fixture checks, including progressive and legacy exchanges. Audio observations and providers in that fixture are simulated.
- Installed configured model/TTS generated two valid WAVs without live conversation records. First audio 2,041 ms, total 3,372 ms; model finished at 1,935 ms. No audio heard or production-latency guarantee.
- CLI connected through installed Apache/WebSocket and stopped cleanly. Removed only its exact not-ready probe context. Final original-column row hashes match for all 38 runtime and 107 shared tables. Keys, server configuration and 128 non-deployed files are unchanged.

Codex reviewed source/artifact pairing, permissions, legacy compatibility, packaging, backup restoration and cleanup. Existing standards review applies to unchanged runtime code; no separate-agent review claimed. Evidence: `D:/build/chim4-progressive-deploy/`. Server backup: `/var/backups/chim4/progressive-20261023T161759Z`.

Skyrim was not launched. Actual playback, subtitles, spatial sound, interruptions and engine completion remain unchecked. No commit, push or PR.

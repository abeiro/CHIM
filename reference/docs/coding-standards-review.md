# Coding standards review — CHIM_4 (C++ SKSE plugin)

## In-memory voice playback — 2026-10-28

Codex implemented and reviewed this batch in the current chat, following the user's Codex-only direction. There was no separate author/reviewer or Claude pass. GameVoice remains the playback owner; its private Playback record owns one source voice, callback and immutable WAV. Existing worker scheduling, fences, receipts, BFA eligibility and capture holds remain. No new source file, manager, worker, setting or save data was introduced.

**Coding standards check:** purpose/method comments, camelCase names, four-space C++ indentation, existing CMake tab style, same-line braces, private ownership, RAII buffer/source lifetime, atomic-only callback communication, game-thread API access, bounded PCM spans and explicit HRESULT failure handling were inspected. SDK override names remain unchanged. The process-lifetime endpoint intentionally follows the existing never-destroyed GameVoice lifetime. DestroyVoice runs only on the game thread and synchronizes before buffer/callback destruction; native faults are not caught or claimed contained.

Review corrections: check X3DAudioInitialize failures; use the Windows 10 SDK target consistently instead of CommonLib's inherited Windows 7 setting; isolate the GetObject SDK macro collision; round processed milliseconds up for sub-millisecond complete clips; read callback error after source state; retain narrated/mixed-role audio as well as dialogue; never treat a partial drained buffer as spoken. BFA's previous elapsed-time clock gap is resolved in source by SamplesPlayed / sampleRate. The prior BFA-only byte-handoff names are now keepAudio/takeAudio.

Validation: x64 Release chim/chim_probe; 22 off-repository checks against actual parser, ticket, completion classifier and capture-gate code; git diff --check. No test files or generated artifacts added to the repository. Exact build, artifact/import, publication and controller deployment receipts live under D:/build/chim4-audio-playback. No game, audio-device or provider test was run. Audible output, native category volume, spatial behavior and BFA timing/cleanup remain human acceptance gates; device replacement requires a Skyrim restart.

## SkyUI MCM — 2026-10-27

Reviewed the six-setting startup overlay, closed source labels, one-page MCM assets and paired optional package admission. New methods have purpose comments, camelCase names, four-space indentation and same-line braces. Shared parsing and binding/appearance validation are reused by both input files; collision resolution still runs once afterwards. The DLL only reads settings during startup and introduces no worker, listener, live binding or VM call. The Papyrus subclass is an empty framework registration script; the ESP has one quest and the player reload alias, with no vanilla overrides. No existing coding-standard finding was broadened into this change.

Validation: x64 Release `chim` and `chim_probe`, focused actual-parser probes, JavaScript syntax, official JSON schema, pinned Papyrus compile, and independent SSEEdit record/reference checks. Native MCM registration and save reload remain untested.

## BFA — 2026-10-27: optional mouth animation for native voice (source only)

New `src/features/voice/FacialAnimation.{h,cpp}` integrates the Better Facial Animations provider. `BFA_API.h` is the unmodified provider header, copied from CHIM `origin/main` `e0deb10`; its git blob is `9ef767c` in both repositories. It is vendored like `PrismaUI_API.h` and is not restyled. Only CHIM's public BFA contract is used: discovery, Prepare/Start/Seek/Stop/EndUtterance and the listener. CHIM's 16-phoneme, `voiceTimer` and face-reset fallback, its DirectX `AudioManager`, AudioUtil and settings are not ported. `GameVoice` keeps owning the audio, fences, one-voice order and receipts. `VoiceTicket` gains only `keepFacialAudio`/`takeFacialAudio`. `VoicePlayer::process` keeps the verified body of a `spokenAllDialogue` job (at most 16 MiB) instead of freeing it. `run()` drops any bytes left once `process()` returns. Exact behaviour: `docs/s7-voice.md`, "Mouth animation".

**Coding standards check:**

- **Rules checked:** purpose comments on both new files; a comment on every new method and member, with two or more lines on the longer ones; PascalCase types, camelCase methods and variables with `arg`/`member` prefixes, UPPER_SNAKE_CASE constants; four spaces and same-line braces; RAII locks; thread safety; game-thread affinity; ownership; error handling.
- **Threads:** BFA's event thread only copies a matching event into the never-destroyed `WatchedLine` slot under its own mutex. That callback makes no game, log or BFA call and catches everything. All BFA calls and `ActiveVoice::facial` run on the game thread, and no BFA call is made under the slot's mutex. No thread, queue, watchdog, setting or UI is added.
- **Failure isolation:** `FacialAnimation` methods and `GameVoice::followFacial` are `noexcept`. The byte transfer and the BFA log lines are guarded, so no BFA path changes playback, receipts, deadlines or holds. Every path that releases the active slot ends that slot's line once: `endActive`, the spoken branch and `failVoiceTask`. So do start failures after Prepare (`stopAndFail` and the catch).
- **Exact checks:** `git diff --check` (no output); no tab in added C++ lines (CMake keeps its existing tabs); no added C++ line over 161 characters; every changed or new file uses CRLF in the worktree. The vendored header's blob matches the donor. MSVC 2022 `/Zs` syntax-only compiles produced no diagnostics in this repository's files and exited 0: `FacialAnimation.cpp` and `GameVoice.cpp` with the plugin flags (`/std:c++latest /permissive- /Zc:preprocessor /W4`, forced `PCH.h`), and `voice.cpp` with the `chim_transport` flags (`/std:c++17 /W4`). They used the existing CommonLibSSE-NG, nlohmann and httplib checkouts under `D:/build/chim4-notification-20261017`. The author's first pass ran no object, link, full build or probe. After the first correction, Codex ran an offline x64 Release build of the `chim` and `chim_probe` targets from this checkout: `D:/build/chim4-tyler-lipsync-bfa/build-final.log` shows `chim.dll`, `chim_transport.lib` and `chim_probe.exe` produced with no warning or error lines, and `build-final.exit` holds `0`. That build predates the second correction below, which Codex rebuilds separately. A build is not native game or BFA proof.
- **Second correction (independent exact-source review, low findings):** a refused or throwing `Start` no longer leaves the line marked started for later `Seek` calls; it ends that exact line (`Stop`, `EndUtterance`, `kAborted`) once, with no retry, and the voice plays on. A listener refusal that still returned an ID unregisters exactly that ID, guarded against a provider exception. `followFacial` logs `voice_face_started` and `voice_face_released` separately when both are first seen in one check, so the only animation proof is not lost. Checked: `git diff --check`, CRLF kept, no added tab. Not compiled by the author.
- **Remaining gaps (open):** a global (`connectedInterface`) holds the discovered interface, game thread only, instead of a singleton class. There is no `chim_probe` or offline coverage of `FacialAnimation` or the byte transfer. The BFA clock is an elapsed-time estimate, not the audio device position.

**Not tested:** no game, BFA, Skyrim AE 1.6.1170 run or visual check. BFA discovery, the interface size, events, sync quality and face hand-back are unverified, and animation is not claimed.

## C2/C3 — 2026-10-27: chat panel model, menu pages and chat turn wire

Commits `cb62984` (ChatPanelModel), `13e3cd7` (MenuPages) and `6aa3af0` (ChatTurnProtocol), checked as integrated at `88eed0b` together with C1c. No behaviour change is intended, apart from the stricter narrator acknowledgement described below.

- **C2 chat: `ChatPanelModel` (`chat.h`/`chat.cpp`)** holds the panel's turn and transcript state and its transitions (open, close, narrator select, begin, withdraw, cancel, apply result, check/record reply, voice start and end). It has no lock and makes no game, Prisma, worker, context or voice calls. **`ChatPanel` still owns** the session, target identity, fences, narrator catalog, Prisma view, focus and `memberMutex`, applies each transition under that lock, and makes every side-effecting call around it in the old order. The only direct writes left are the narrator catalog's loading and result notices (`ChatPanel.cpp:334`, `:347`), and `ChatPanel.h:4-7` and `chat.h:158-160` now say so.
- **C2 menu: `MenuPages` (`MenuMessages.h:78-86`)** is the single copy of the five page answers, `historyBefore` and `learnedParent`, held once as `MasterMenu::memberPages` on the game thread. `fitSnapshot`, `pageCursor`, `targetRequest` and `nextToken` are pure and replace repeated blocks. **`MasterMenu` still owns** the session, focus, context/load/target checks (`contextMatches`, `sessionCurrent`), command routing and worker dispatch.
- **C3: new `src/features/chat/ChatTurnProtocol.{h,cpp}`** (in `chim_transport`; no HTTP, clock or game) builds the submit body and route and strictly reads the submit acknowledgement, polled turn, progressive speeches list, refusal, cancel reply and narrator presentation acknowledgement, in the old order of checks. **`ChatWorker` still owns** the worker slot, posting and retries, deadlines, cancellation, narrator presentation and receipt order. The cancel route now comes from `DialogueTurnProtocol::CANCEL_PATH`.
- **Shared presentation protocol, one receipt per turn.** The narrator receipt is now built by `DialogueTurnProtocol::presentationReport` and checked by `acknowledgesPresentation` (via `ChatTurnProtocol::readPresentationAck`), the same code `RequestHandler::reportPresentation` uses for actor turns. Two senders remain by design, each for a different turn kind: `RequestHandler` for an actor turn, and `ChatWorker` (`chat.cpp:1059-1086`) for a narrator turn. This gives one receipt per turn only under the current server: at ChimServer `origin/unstable` `2d7354b`, `MessageManager::notifyTurn` returns `native_foreground_poll` for `target_kind` narrator before any relay (`MessageManager.php:606-607`, checked for this entry), so `RequestHandler` never sees a narrator turn. The `chat.cpp:1067-1068` comment is tied to that revision. If the server later notifies narrator turns, this needs revisiting.
- **Stricter narrator acknowledgement:** it now also requires `accepted:true`, matching fences and a matching `presentation.reason` (null when presented). A failing 200 still ends the receipt loop, `narratorAttempted` still prevents a second presentation, and the poll settles from the stored turn, so it fails closed.

**Build:** `D:/build/chim4-tyler-client-integration/codex-build-integrated.exit` holds `0`. The build directory is configured from this worktree with Visual Studio 17 2022, platform x64. `codex-build-integrated.log` shows `chat.cpp`, `ChatTurnProtocol.cpp`, `MenuMessages.cpp`, `NpcDetails.cpp`, `requests.cpp` and `MasterMenu.cpp` compiled, then `Release/chim.dll`, `Release/chim_transport.lib` and `Release/chim_probe.exe` linked, with no line containing "warning" or "error". `chim.dll` (14:17:45) and `chim_probe.exe` (14:17:46) are newer than every source file (latest 14:16:46).

**Independent reviews (Claude Opus 5.5 alone, source only, no builds):**

- `TYLER-I-CHATPANEL-STRUCTURE-FINAL-REVIEW-RAW.json`: no blocker or high; traced each moved chat transition, the lock and call order and the reply-pointer lifetime. Lows L1 (comments overstated single ownership) and L3 (`[[nodiscard]]`) are fixed in the final source; L4 is this entry.
- `TYLER-J-MASTERMENU-STRUCTURE-REVIEW-RAW.json`: no blocker or high; render keys, context checks, paging, oversize order and browser focus preserved. The wrong "Only one fetched answer" comment is gone and `requestNarration` now explains its hand-built request (`MasterMenu.cpp:747`); this entry closes the documentation low.
- `TYLER-L-CLIENT-C3-REVIEW-RAW.json` (at `13e3cd7`): confirmed C2 equivalence and the integrated typed-chat path; rated `ChatWorker`'s hand-built narrator receipt and inline wire as high (structural). `6aa3af0` resolves both by moving the wire to `ChatTurnProtocol` and the receipt to the shared protocol.
- `TYLER-M-CHATWORKER-REVIEW-RAW.json`: no blocker or high; submit, poll, speeches, narrator receipt, cancel and log names unchanged except the stricter acknowledgement. It found the author's server citation was the wrong checkout; the comment now cites `2d7354b`. Its errorCode comment low is fixed (`ChatTurnProtocol.h:38-39`). Those two comment fixes came after that review and were checked only for this entry.

**Coding standards check:**

- **Rules checked:** purpose comments on the new files and changed headers; a comment on each new method; PascalCase types, camelCase with `arg`/`member` prefixes, UPPER_SNAKE_CASE constants; four spaces and same-line braces; ownership and lock scope (no Prisma, HTTP or game call added under `memberMutex`); no new thread, lock, queue or engine call; C++17 in `chim_transport`; CMake source list.
- **Exact checks for this entry:** `git diff --check 1054a63 HEAD` (no output); no tab in added source lines; every line of the eight changed C2 files and both `ChatTurnProtocol` files ends in CRLF; reading of the lines cited above; the server lines at `2d7354b`; the exit file, log, build cache and timestamps above.
- **Remaining gaps (justified, open):**
  - Six added lines are 162–196 characters (no limit in the standards; nearby code is as long). Dense one-line blocks remain in moved code.
  - Duplicated helpers: `unsignedMember`, `MAX_REVISION` and `MAX_LOAD_GENERATION` in both `chat.cpp` and `ChatTurnProtocol.cpp`; `ridHex` duplicates `formIdHex`; `chat.cpp` keeps its own `MAX_POSTS`/`POST_BACKOFF`.
  - `ChatWorker::process` is still about 240 lines (`chat.cpp:875-1114`), mixing posting, polling, narrator presentation and receipt.
  - `ChatPanelModel` lives in root `chat.h`/`chat.cpp`, and its single ownership is a convention (public fields), not enforced.
  - `MenuMessages.cpp:293` keeps the `0xFFFFFFFFu` literal.
  - Two cancel senders are unchanged. Action coordination stays in `RequestHandler` on purpose, as its only owner.
  - No `chim_probe` coverage of `ChatPanelModel`, `fitSnapshot`, `pageCursor` or `ChatTurnProtocol`; the external S103 probe script must be adapted before it can run against the moved `ChatState`.
- **Authorship process limit:** the initial C2 author runs (`TYLER-I-…-AUTHOR-RAW.json`, `TYLER-J-…-AUTHOR-RAW.json`) record the launcher's `claude-opus-5-5` but not raw per-model usage. The later correction and review runs, and the C3 author run, have raw Opus-only `modelUsage`. Those later reviews cover the source, not who wrote the first C2 drafts, so this limit stays open.

**Tyler outcome #4 is not yet accepted at source level.** No owner is missing: `RequestHandler` stays the only action coordinator on purpose, and the `ChatWorker` and helper duplication above is justified low debt. Source acceptance waits on two things: verified private unstable publication of the C2/C3 commits (`cb62984`, `13e3cd7`, `6aa3af0`), and a decision on the initial C2 author runs' missing `modelUsage`. Native and in-game acceptance is a separate step.

**Not tested:** no game, server, probe, runtime, visual or deployment check. The build shows only that the integrated source compiles and links.

## C1c — 2026-10-27: actor activation discover wire moved to NpcDetailsMessages

The `discover` exchange's wire handling moved out of `RequestHandler::approveActors` into `NpcDetails`. No behaviour change is intended. The change touches `src/features/npc/NpcDetails.{h,cpp}` and `src/requests.cpp` only.

- **`NpcDetailsMessages::discoverBody`** builds the discover request from a new `NpcDiscovery` value (the five fences and the captured actors text). It applies the same 1 to 32 object check and the same plugin lower-casing (now through the existing `asciiLower`), and returns the same keys and values, or an empty string on bad input. **`readDiscoverAck`** rebuilds that request from the same `NpcDiscovery` and applies the old checks unchanged: echoed fences, one answer per sent actor, no repeated RID, rid/plugin/local form ID match, and consistent approved/excluded reason and preference. It returns the approved RIDs in acknowledgement order, or `nullopt`. The route is the existing `ACTIVATION_ROUTE`, which holds the same string as the old literal.
- **`RequestHandler::approveActors`** still owns the context and deadline checks before the post and after the acknowledgement, the single read of `instanceId()`, and the `postWithRetry` call with the same event (`actor_activation`), summary and deadline. It is still the coordinator used by dialogue capture and action registration.
- **Distinct operation semantics are kept.** Status and preference still use `requestBody`/`readResponse` and the NpcDetails worker, and those functions are unchanged. Discover still lower-cases the plugin, accepts up to 32 actors without the hex-ID and plugin-name checks, returns RIDs instead of an `NpcDetailsResult`, and is sent through `RequestHandler`, not the worker.

**Size:** 103 lines added and 50 deleted across the three files (this entry is not counted). `requests.cpp` went from 1,581 to 1,540 lines.

**Review:** an independent source-only review by Claude Opus 5.5 alone (no subagents), kept in `D:/build/chim4-campaign/TYLER-N-ACTOR-ACTIVATION-REVIEW-RAW.json`. It ran before the build result was available. It found no blockers and no high findings, and compared every check, the request keys, the retry path and the lifetimes against `HEAD`. Its process finding, that the C1/C1b gap text still called `approveActors` inline, is resolved by this entry. Its other low findings existed before this change and are unchanged; see the remaining gaps below.

**Build:** an x64 Release build of the `chim` and `chim_probe` targets from this checkout, in `D:/build/chim4-tyler-activation-protocol/build-vcpkg`. `D:/build/chim4-tyler-activation-protocol/codex-build.exit` holds `0`. `codex-build.log` shows `NpcDetails.cpp` and `requests.cpp` compiled, then `chim.dll` and `chim_probe.exe` linked, and has no lines containing "warning" or "error". The binaries are timestamped 14:14:19 and 14:14:21, after the last source change at 14:07:21.

**Coding standards check:**

- **Rules checked:** a comment on every new function and struct (the two longer functions have two or more lines); camelCase names with `arg` prefixes and PascalCase for `NpcDiscovery`, with its fields aligned like its neighbours; four spaces and same-line braces; no new raw ownership; failure reported by `nullopt` or an empty string, with no new exceptions; no new thread, lock, queue or game access; C++17.
- **Exact checks:** `git diff --check` on the source diff, with no output; no added line over 160 characters; no tabs in added lines; the three changed files are ASCII with CRLF endings; the exit file and the log lines above.
- **Remaining gaps (existing, open):**
  - The match lambda indexes `sent["rid"]` and `sent["local_form_id"]` on a `const json` without checking that they exist. Both current callers always build those keys; the old code had the same exposure.
  - `asciiLower` uses `std::tolower`, which depends on the C runtime's global locale. Nothing in `src` changes the locale, and the old code behaved the same, but the comment claims more than the code guarantees.
  - `readDiscoverAck` parses the acknowledgement before checking that the request is valid. This is harmless because the caller never posts an empty body.
  - `requests.cpp` now includes `features/npc/NpcDetails.h`, which brings in its threading headers.
  - There are no tests for `discoverBody`, `readDiscoverAck` or `approveActors`.

**Not tested:** no server run, no game run, no probe or runtime run and no deployment. A successful build does not show that the request bytes or acknowledgement checks match ChimServer, or that dialogue activation and action registration behave the same in game.

## C1b — 2026-10-27: RequestHandler structural split, location wire extracted; action sends reviewed and left in place

Claude (Opus 5.5) moved the stored-request and location result wire out of `RequestHandler` and moved the FormRef JSON writer declarations into the neutral `json_http.h`. Their definitions stay in `requests.cpp`. The action endpoint sends were reviewed and intentionally left in `RequestHandler`. No behaviour change is intended.

- **New `src/features/location/LocationQueryProtocol.{h,cpp}`** (compiled into `chim_transport`, no HTTP, game or clock). `readRequest` reads a fetched `chim.request/1` request in the old order of checks: `malformed_json`, `malformed_envelope`, `request_id_mismatch`, `malformed_diagnostic`, `unknown_kind`, `wrong_target`, `not_pending status=<escaped>`, `invalid_expiry`. It returns the kind only when the caller must keep the ID, which is an accepted diagnostic or any player-location query. `resultBody` builds the completed or failed result, still sending a non-finite position as `GAME_NOT_READY`. `acknowledgesResult` moved here unchanged except that it now takes the sent body as a string and parses it itself, as `DialogueTurnProtocol` does. The request and result routes moved here too.
- **`RequestHandler`** still does the duplicate check, the fetch and its log lines, the recent-ID retention (still before the rejection is logged), the `expired` check against the local deadline, the capture, the deadline drop and the single `postWithRetry` call with the same event, summary and deadline.
- **`formIdHex`, `formJson` and `optionalText`** are now declared in `json_http.h` (with `FormRef` forward-declared) and defined in `requests.cpp`, next to `FormRef`, instead of in `DialogueTurnProtocol`. `requests.h` cannot hold them because the plugin target includes it without the JSON library. This partly resolves the C1 gap about these writers: the protocol sources no longer include the chat protocol header for them, but `LocationQueryProtocol.cpp` and `DialogueTurnProtocol.cpp` still depend on `requests.cpp` at link level for the definitions, the same pattern as `validRequestId`.
- **Action endpoints:** nothing moved. `ActionProtocol` already builds and reads the registration, claim and result messages. The remaining code in `registerActions`, `handleActionReady` and `reportActionResult` is the send itself: the registration retry rule (any 5xx, two attempts, a currency check between them), the steady-clock read just before the claim, the single unretried claim and result posts, and the log line for each outcome. Moving those sends into `ApiWire` would need a new helper used once, or would change the retry rules.

**Size:** about 261 code lines added and 141 deleted, including the 202 lines of the two new files (this entry is not counted). `requests.cpp` went from 1,650 to 1,581 lines.

**Build:** an x64 Release build (Visual Studio 17 2022, platform x64) of the `chim` and `chim_probe` targets from this checkout, in a new build directory, `D:/build/chim4-tyler-request-endpoints/build-vcpkg`. It was configured offline from the existing dependency cache, with no vcpkg install and FetchContent disconnected. `D:/build/chim4-tyler-request-endpoints/build.log` shows `requests.cpp`, `DialogueTurnProtocol.cpp` and `LocationQueryProtocol.cpp` compiled, then `chim.dll` and `chim_probe.exe` linked. The build exited with code 0 (`D:/build/chim4-tyler-request-endpoints/build.exit`), and the log has no MSVC warning or error lines. The binaries are timestamped 13:49:35 and 13:49:38, after the last behavior/code change at 13:43:56. A later whitespace-only indentation fix to `requests.cpp` at 13:53:22 was not rebuilt.

**Coding standards check:**

- **Rules checked:** a purpose comment on each new file and a comment on every new or moved function (the longer ones have two or more lines); camelCase names with `arg` prefixes; UPPER_SNAKE_CASE constants and enum values; four spaces and same-line braces; CRLF line endings, no tabs and no trailing whitespace (`git diff --check`, plus `git diff --no-index --check` on the new files); no line in the new files over 160 characters. Also checked: the order of checks and the rejection text against `HEAD`; the ID is still kept in exactly the old cases; the location result has the same JSON keys and values; the same acknowledgement rule; no new thread, lock, queue or game access; C++17; and the CMake source list.
- **Remaining gaps (justified, open):**
  - `approveActors` is still inline in `RequestHandler`. It is the `discover` exchange on `/api/v1/game/characters/activation`, used by both dialogue capture and action registration. Its body and acknowledgement checks belong with the activation messages in `NpcDetails`, which was outside this batch's scope. **Resolved in C1c:** the body and acknowledgement checks moved to `NpcDetailsMessages`; `approveActors` stays in `RequestHandler` as the coordinator.
  - `acknowledgesResult` now parses the sent body once per acknowledgement, at most three times per query. This adds only small, bounded work.
  - The `captureTurn` call over 160 characters, the redundant alias in `readNotice` and the tabs in `CMakeLists.txt` are unchanged from C1.

**Still open:** `validRequestId` and `validVoiceType` remain in `requests.cpp` and are used by the protocol sources, and so do the definitions of `formIdHex`, `formJson` and `optionalText`. The file-local copies of the HTTP constants and readers in `chat.cpp`, `voice.cpp`, `context.cpp` and `ActionProtocol.cpp` are unchanged. C3 is partly done; see the C2/C3 entry.

**Not tested:** no game run, no server run, no probe or runtime run and no deployment. No new tests were added. A successful build does not show that the location query, the diagnostic log or any action path behaves the same in game.

## C1 — 2026-10-27: RequestHandler structural split, first batch

This batch moves code out of `RequestHandler` (`src/requests.cpp`). No behaviour change is intended. The responsibilities are now split as follows:

- **New `src/core/ApiWire.{h,cpp}`** (compiled into `chim_transport` only, no game access, and does not include `requests.h`). It defines `ApiClient`/`makeApiClient`, `getTurnResource`, `postTurnRequest` and `dumpJson`, whose declarations stay in `json_http.h`. It also holds the bounded retry POST of one serialized body: `postWithRetry` and `PostOutcome`, previously a `RequestHandler` member template, with the same retry policy. The strict JSON member readers its callers share (`stringMember`, `revisionMember`, `uint32Member`, `expiryMember`, `transientStatus`) live here too.
- **New `src/features/chat/DialogueTurnProtocol.{h,cpp}`**, the `chim.dialogue_turn/1` wire side with no HTTP or game access. It reads dialogue notifications, the fetched turn (capture, reply and progressive phases) and the progressive speeches list into typed values, reporting the first failing check in the old order. It also builds the snapshot, presentation and cancel bodies and checks that their acknowledgements echo exactly what was sent. It changes no fence state and measures no deadline. It does not present, play or post anything.
- **`RequestHandler`** keeps the fence state, deadlines, order of checks, presentation, voice dispatch and every receipt post. Speech receipts stay with `VoicePlayer`/`VoiceTicket`. `pollSegments` now delegates to three new methods: `advanceSegmentTicket`, `finishSegments` and `presentNextSegment`.

**Size:** about 1,339 lines added and 883 deleted, counting moved code (222/883 in tracked files plus 1,117 lines in the four new files). `requests.cpp` went from 2,309 to 1,650 lines. `CMakeLists.txt` adds the two new source pairs to `chim_transport`, and `json_http.h` only updates its "Defined in" comments.

**Build:** an x64 Release build (Visual Studio 17 2022, platform x64) of the `chim` and `chim_probe` targets from this checkout. `D:/build/chim4-tyler-request-structure/fix-build.log` shows `ApiWire.cpp`, `DialogueTurnProtocol.cpp` and `requests.cpp` recompiled, then `chim.dll` and `chim_probe.exe` linked, with no errors or warnings in the log. The binaries are timestamped 13:32:40, after the last source change at 13:32:12. The log does not record an exit code.

**Review:** an independent, exact-final source review by Claude Opus 5.5 alone (no subagents), kept in `D:/build/chim4-campaign/TYLER-H-REQUEST-STRUCTURE-FINAL-REVIEW-RAW.json`. It found no blockers and no high findings, and confirmed the six earlier corrections. It traced the capture, reply, progressive, ending and cancel paths and the single sender of each receipt against `HEAD`.

**Coding standards check:**

- **Rules checked:** purpose and method comments on every new and moved function; camelCase names with `arg`/`member` prefixes; UPPER_SNAKE_CASE constants; four spaces and same-line braces; CRLF endings, no tabs and no trailing whitespace in the new files; lines of 160 characters or fewer in the new files. Also: checked `at()`/`find` access in the changed readers; ownership (the parsed turn is held by value and `SegmentIdentity` is a copy); thread affinity (only the side-effect-free `readNotice` runs on the receive thread); bounded queues and timeouts; C++17; the CMake source list; and no external symbol collisions.
- **Remaining gaps (justified, open):**
  - `formIdHex`, `formJson` and `optionalText` were generic form writers placed in the chat protocol header. Partly resolved in C1b: they are now declared in `json_http.h`, but they are still defined in `requests.cpp`, so the link-level dependency on that file remains.
  - The changed `captureTurn` call at `requests.cpp:756` is still over 160 characters. It was already over at base.
  - `readNotice` keeps a redundant `const auto& data = argData;` alias.
  - `CMakeLists.txt` still uses tabs (existing gap 3.1).
  - This entry resolves the review's process finding that this batch had no entry here.

**Still open (C1 does not complete the client structure or item 4):**

- C1b moved the location request and result wire into `LocationQueryProtocol`. The action endpoint messages were already in `ActionProtocol`; their sends stay in `RequestHandler` by design (see C1b). C1c moved the `approveActors` discover body and acknowledgement checks into `NpcDetailsMessages`; `approveActors` itself stays in `RequestHandler` as the coordinator of context, deadline and retry.
- `validRequestId` and `validVoiceType` are still defined in `requests.cpp` but used by `DialogueTurnProtocol.cpp`. That is a mutual dependency at definition level, though not a header cycle.
- `chat.cpp`, `voice.cpp`, `context.cpp` and `ActionProtocol.cpp` keep their own file-local copies of `HTTP_MAX_TIMEOUT`, `stringMember`, `revisionMember` and `transientStatus`.
- The generic form writers are declared in `json_http.h` since C1b, but a neutral home for their definitions is still undecided (see above).
- C3 is partly done; see the C2/C3 entry.

**Not tested:** no game run, no server run, no probe or runtime run, and no deployment. A successful build does not show that in-game behaviour is unchanged.

## P3i — 2026-10-27: voice-ended lifecycle recovery

Claude (Opus 5.5) made `ChatPanel::voiceEnded` recoverable after a C++ exception. The owner check now copies the panel session under the lock, then builds the terminal status and message outside it before any state changes, so a failure there leaves voice ownership intact and GameVoice's single retry applies the whole ending. The commit retakes the lock and rechecks the same session and turn, so a panel that closed, reopened or moved on is never touched; after the recheck it only clears and moves, which cannot throw. A `render()` that throws after the commit sets `memberRenderOwed` and rethrows for GameVoice to log; `applyDeferredRender` now also catches a failing deferred render, marks it owed again and logs `chat_render_deferred_error` without stopping the other views' deferred work. A stale ending still returns at the first check without allocating. Ticket receipt, Stop handling and replay are unchanged.

**Coding standards check:** method comments on `voiceEnded` and `applyDeferredRender` and intent comments on the recheck and commit were updated; camelCase `member`/`arg` names, four spaces and same-line braces, CRLF endings kept; game thread only, the existing mutex guards both state reads and the commit, and there is no new member, helper, thread, lock, file or product test file. Validation recorded here: an independent source review with no blockers, `git diff --check`, and, after rebasing onto `origin/unstable` `9ae5759`, a Codex x64 Release build of the `chim` and `chim_probe` targets from this checkout that exited 0 and produced `chim.dll` and `chim_probe.exe`. The build is not a runtime test; no failure-injection probe, visual check or in-game run was performed. Limits: recovery covers C++ exceptions only (SEH faults under `/EHsc` are not contained); an owed render is sent only on a later recovery step or event, so the panel can show the old state until then.

## P3h — 2026-10-27: busy voice transcription refusal

Claude (Opus 5.5) resolved the busy-transcription refusal in `ChatPanel::send`. A push-to-talk or open-mic transcription that finished after the panel became busy (an active, worker or cancelling turn) went through `refuse()`, which set status `error` and replaced the `Sending...`/`Cancelling...` message while the turn was still live. Because `canCancel` requires status `sending`, that also disabled Cancel for the active turn. If focus was also lost, the focus refusal ran first and did the same. The busy check now runs first for voice text and, like the P3e stale-hold notice, writes nothing to the panel: it shows the existing `Voice transcription was not sent. Finish or cancel the current request first.` text as a native notice when a game is loaded and no blocking menu is open, and returns false. Status, message, turn ownership, worker state, draft, Send/Cancel availability and focus are untouched, and no render is issued. An idle panel still gets the focus-lost refusal unchanged. Typed send, the voice-cleanup refusal, the later busy guard, wire formats, server behaviour and STT capture ownership are unchanged; the caller still disarms open mic after any failed automatic send, as before.

**Coding standards check:** the method comment on `send` and an intent comment on the reordered check were updated; camelCase `member`/`arg` names, four spaces and same-line braces, CRLF endings kept; game thread only, the existing mutex is held only to read turn state, and no new member, helper, thread, file or product test file. Validation: x64 Release build of `chim` and `chim_probe`, and `git diff --check`. No in-game run: the notice's visibility and the panel's unchanged look during a late transcription are unverified.

## P3g — 2026-10-27: progressive line stop uncertainty

Claude (Opus 5.5) resolved the P3d progressive limit, following a read-only design that Claude rechecked against the current `VoiceTicket`, `VoicePlayer`, `RequestHandler` and `GameVoice` source before implementing. `VoiceTicket` gains one immutable, optional `memberSequenceLine` (constructor argument `argSequenceLine`, accessor `sequenceLine()`). `VoicePlayer::endSequence` takes the line ticket as `argLine` before the defaulted output hold. It still creates a fresh control ticket, finishes it not_spoken with no synthetic claim and sends no receipt or extra delivery report. `RequestHandler::endSegments` passes its exact current `turn.ticket`, which may be null. In `GameVoice::settleEnded`, after the per-line early return, a sequence ending cancels its retained line, so a queued start can no longer claim playback. If the active voice holds that exact line ticket, the ending stops and settles it on the game thread through `endActive` before releasing the turn and classifying. A match by turn ID alone is never used, so a newer or unrelated voice is never touched. The ending is reported as `STOP_UNCERTAIN` when either the ending or its retained line recorded an unconfirmed stop, so a progressive turn with an unconfirmed line stop never shows a plain spoken or not_spoken result. The global output hold, the line's own receipt, P3f callback containment and the bounded deferred endings are unchanged. Running `settleEnded` again through `retryEnd` is safe: the cancel is first-wins, `ActiveVoice::stopped` prevents a second Stop, and the flag never clears.

Why earlier lines need no list: `pollSegments` replaces `sequence.ticket` (only at the `dispatch` assignment) only after the previous ticket `ended()` and `spoken()`. When it matches the current line, `deliveries[completed] == "spoken"` is also required. A spoken ticket cannot be stop-uncertain. `finish(true)` exists only in `step()`'s natural-end branch, which clears the active slot without a Stop. Every `stopHandle` call (`endActive`, `startTicket`'s `stopAndFail` and its catch, `failVoiceTask`) runs before a not_spoken `finish` on the same game-thread path, and the first `finish` wins. Caveats: a spoken ticket whose speech ID no longer matches `metadata[completed]` is replaced without a second receipt check, but it is still spoken and was never stopped. After a refused presentation, `lastJob` can be newer than the retained ticket; the retained ticket is then an earlier spoken line and has no effect. The proof depends on SKSE running game-thread tasks one at a time and on this stop/finish pairing, so recheck `finish(true` and `stopHandle(` when either changes.

**Coding standards check:** purpose comments on the new constructor argument, member, accessor and `endSequence` parameter, and on the changed call site. `settleEnded` has multi-line intent comments for the line stop and the ordering argument. Names are camelCase with the `member`/`arg` prefixes; formatting is four spaces and same-line braces, with CRLF kept in the C++ sources. There is no new helper, lock, thread or allocation on the game thread beyond a reason string. Thread affinity: the line pointer is set once on the request worker before the ending is queued and is never written again; the Stop and active-slot access run only on the game thread. Validation: x64 Release build of `chim` and `chim_probe` and `git diff --check`. **Open / unverified:** no in-game, deployed or runtime validation. The engine's `Stop`/`IsValid` behaviour and the panel's "could not confirm" message for progressive turns are unobserved, and no crash or native gameplay proof is claimed. A final ending dropped from a full deferred list, or abandoned after its retry, still never reaches the panel; this is existing behaviour, and the output hold stays uncertain. While its ending is pending, the retained line ticket, and so its output hold, lives slightly longer.

## P3f — 2026-10-27: GameVoice deferred task exception containment

Claude (Opus 5.5) contained C++ exceptions inside the queued GameVoice start, state-check and ending tasks; before this, only the `AddTask` enqueue was guarded. A start or check failure runs the new noexcept `failVoiceTask`: it settles the ticket as playback_failed and, only while that exact ticket is still the active voice, stops its handle, releases its voice turn and clears the slot, each step under its own guard, then logs with `Log::writeFailure`. `stopHandle` is now noexcept: a C++ throw before the engine's acknowledgement keeps the output hold and reports STOP_UNCERTAIN. A new `ActiveVoice::stopped` flag, set after our Stop or when playback ended on its own, keeps `endActive` and `failVoiceTask` from stopping the same handle twice when a later step threw. A check fails only the ticket active when it began, and the poll flag is still cleared first. In `startTicket`, a throw while settling or stopping the older active voice releases only that exact older ticket through `failVoiceTask` before the new ticket fails; `step()` never activates a voice, so a newer one is never touched. A built sound with no owner yet is stopped before rethrowing (`stopAndFail` clears `handleOpen` before its stop, so that sound is never stopped twice). `endActive` and the spoken branch of `step` release the slot before logging. In the ending task, a recovery-step failure is logged without skipping the ending. A `settleEnded` failure re-keeps the exact ticket once through `keepEnd`/`retryEnd`, with a fixed per-slot `memberDeferredRetried` flag. If that retry also throws, the ending is given up: only the output hold is marked uncertain, one `voice_end_error_abandoned` line is written, and the later endings still run. `applyDeferredEnds` settles each ticket under its own guard before its best-effort `voice_end_recovered` line, so a failed log line never blocks or re-keeps an ending. Wire formats, delivery reports, UI and scheduling are unchanged; no thread, scheduler or dynamic storage was added.

Checked: purpose and method comments on the new and changed methods and blocks, camelCase `member`/`arg` names, four spaces and same-line braces, CRLF endings kept in both source files, a bounded fixed array, no new thread or lock, and no file outside GameVoice and this paragraph changed. Validation: x64 Release build of `chim` and `git diff --check` only; no failure-injection probe or in-game run. Limits: these guards cover C++ exceptions only. Under `/EHsc`, SEH engine faults (such as access violations) are not contained, and engine sound calls are assumed not to throw C++ exceptions. An abandoned ending never reaches the chat panel, which can stay on its speaking status, and may leave its voice turn held; how long that lasts was not verified. If `ChatPanel::voiceEnded` throws after clearing its turn, the retry cannot repair that panel update. (Historical: addressed for C++ exceptions by P3i, which leaves a failed render owed.) A failure in a log line or in the panel's `voiceStarted` still ends a healthy voice as playback_failed, failing closed. A failure while replacing an older voice also fails the new ticket.

## P3e — 2026-10-26: stale push-to-talk hold feedback

Claude (Opus 5.5) implemented stale-hold feedback in ChatPanel. Before this, close, load, menu or focus cancellation already stopped capture, but if the push-to-talk key-up was then lost, `memberVoiceHeld` stayed set and silently swallowed a later intentional press. `cancelVoiceInput` now marks a held latch as stale and leaves the latch set. Clearing it there could let a key-down resent by the game start a new recording. While the hold is stale, each key-down cancels and pauses automatic capture, and never opens the panel or starts push-to-talk. The first such key-down shows the existing `Voice input is unavailable. Release and press again.` guidance: in the panel only if it is open and idle (`voiceIdle()`: a session and no active, worker, cancelling or voice turn), otherwise as a native notice when a game is loaded and no blocking menu is open. A hidden panel, or an open panel with a turn in progress, is never written to, so an active turn keeps its `sending` status, message and Cancel availability; the stale branch does not mutate turn state. This gate was added after an independent review found the first version called `refuse()` during an active turn, which set status to `error` and disabled Cancel. The next key-up clears the stale state and runs the existing owner-matched release. Normal push-to-talk and release, open-mic Arm gating while held, context/receipt handling, UI assets, keys, ControlMap/config and worker threading are unchanged. The held latch is still never cleared automatically, and Arm stays refused while a stale hold remains.

Checked: purpose comments on the changed methods and new members, camelCase `member` names, an UPPER_SNAKE_CASE local constant, four spaces and same-line braces, CRLF endings kept, game-thread-only state with no new lock, thread, helper, config, SDK change, file or product test file. Validation was `git diff --check` and source reading only, with no build, probe or game run. Focus loss, key remapping and the game's real key-up/key-down resend behavior are not proven. If a capture is cancelled during the same press that started it, the same guidance can appear twice: once from the existing refusal and once on the next stale key-down. Earlier findings below are unchanged.

## F3 — 2026-10-25: progressive role reader numeric bounds

Claude (Opus 5.5) implemented the bounded F3 compatibility correction. `readProgressiveNarration` previously required `context_revision`, `turn_revision` and `load_generation` in `[1, 2147483647]`, narrower than the paired list/chat readers and the server contract. It now accepts revisions as JSON integers in `[1, 9007199254740991]` and load generation in `[0, 4294967295]`, via a file-local `integerInRange` that reads unsigned values as `uint64_t` and signed values as `int64_t` with a non-negative check before any conversion. Negative numbers, zero revisions, values above each maximum (including UINT64_MAX), floats, bools, strings, null and missing keys still fail. The original JSON values still form the identity, so exact fence matching in callers, role/presentation/receipt checks, parser limits and every other reader are unchanged. The normal native producer was not observed to emit these large values or a ready generation 0; this is protocol hardening, not a fix for an observed session.

Checked: purpose comments on the new constants and helper, camelCase/`arg` names and UPPER_SNAKE_CASE constants, four spaces and same-line braces, CRLF endings kept, no new thread, lock, dependency, file move or product test file. The bounds duplicate `chat.cpp`'s file-local constants rather than factoring shared readers, which was outside scope. Validation: x64 Release build (chim.dll, chim_transport.lib, chim_probe.exe), then the off-repo x64 reader matrix under D:/build/chim4-campaign/f3-client-numeric/candidate/probe, calling `readProgressiveNarration` directly from that build's chim_transport.lib: all 45 limit/type/missing cases (each field below, at and above its bounds, plus float, bool, string, null and missing key) match the contract, and a changed identity against a prior view is still rejected (failures=0). The probe passes JSON text, and nlohmann parses non-negative numbers as unsigned, so the signed in-range branch is covered by reading only, not by a probe case. This is reader acceptance only. No HTTP, worker, gameplay or in-game run was done.

## F5 — 2026-10-25: progressive poll failure attribution

Claude (Opus 5.5) implemented the bounded F5 log-attribution correction. `RequestHandler::run` now keeps `process(item)` in its own boundary, which still ends a live sequence as playback_failed and logs `request_handler_error id=<item id>`. Both progressive polls, idle and after an item, go through the new private `pollSegmentsOrEnd`. It copies the turn ID before polling, so the ID survives `endSegments` resetting the sequence. A throw ends the sequence once as playback_failed, with the original-fence cancel, and logs `segments_error turn_id=<turn id>` with the original exception text. If the ID copy itself fails, the line is written without the ID. The next poll time is set after each poll as before. The parser, accepted wire format, retry budgets, endpoints and UI are unchanged; a wrong-type field is still a failed ending, not accepted input.

Checked: purpose comments on the new method in the header and source and on the changed loop step, camelCase and `member`/`arg` names, four spaces and same-line braces, CRLF endings kept, no new thread, lock, dependency, file move or product test file. The helper removes a duplicated catch at two call sites. Validation: x64 Release build, and an off-repo worker-loop probe under D:/build/chim4-campaign/f5-malformed/candidate (HTTP fixture only, not run in game). The probe covers both poll paths with a wrong-type turn and a deliberately throwing capture item. The same probe run on the unchanged base source fails only on the two attribution checks.

## F4 — 2026-10-25: player cancellation reason for progressive endings

Claude (Opus 5.5) implemented the bounded F4 reason correction. `GameContext::cancelTurn` gains a defaulted player flag that records one exact turn/context-revision slot under the existing mutex, in the same step as the local invalidation, and only for a turn revision at or above the recorded one, so a late cancel of an older turn cannot replace a newer turn's record; `playerCancelled` matches only that turn while the context is still connected, ready and at that revision. ChatPanel sets it only for explicit Cancel and the hotkey and ui_close closes. The menu close is not treated as player-originated, because any blocking menu, including the Main Menu, closes the panel before a context change may arrive; menu, context_changed, focus_failed and view_unavailable closes keep context_changed. `RequestHandler::pollSegments` ends a lost sequence as cancelled only on a match with an unchanged client, otherwise context_changed; every other ending reason, VoiceTicket first-reason priority, ChatWorker cancellation, fences and retry budgets are unchanged. RequestHandler's original-fence `/dialogue/cancel` fallback is intentionally kept, so duplicate best-effort cancellation remains when ChatWorker also posts; no deduplication is claimed.

Checked: purpose comments on the changed and new methods, camelCase names with the `member`/`arg` prefixes, four spaces and same-line braces, CRLF endings kept, no new thread, service, table, dependency, UI asset, file move or product test file, no lock held across calls out of GameContext. The single slot is bounded and is an accepted limitation, not complete cancellation history: if the player cancels a newer turn B before RequestHandler polls an older sequence A, A falls back to the previous context_changed label. Validation is the x64 Release build and off-repo baseline/candidate probes under D:/build/chim4-campaign/f4-cancel/candidate, with the menu and turn-ordering correction re-probed under D:/build/chim4-campaign/f4-cancel/candidate-r2; panel operations are modelled, not driven through Prisma, and nothing was run in game. Earlier findings below are unchanged.

## S118 — 2026-10-25: paired request and confirmed failed ending

Codex implemented the bounded request/acknowledgement and failed-ending correction under the campaign's authorized exhausted-Claude fallback; no Claude retry or pass is claimed. Existing ChatWorker/RequestHandler/VoicePlayer/context and panel ownership remains intact. The new private ending argument separates local stopping from a server cancel and is false at one narrowly validated durable-failure call site. It does not fabricate spoken success or globally override cancelled/stale results. Purpose comments, plain typed state, camelCase/four spaces/same-line braces and existing bounded loops are retained; no new single-use helper, framework, source move, SDK/asset change or product test file was added.

Reviewed full-list/role/target/fence validation, ticket index/UUID/job correlation, previous spoken receipts, exact valid failure reason, deadline/current-context recheck and unchanged local ending/output release. Null receipts use only the existing bounded deadline; explicit cancellation, incomplete generation and invalid observations preserve conservative behavior. A specific old-server error message leaves existing unaccepted typed-draft rules unchanged.

Validation includes full affected x64 DLL/CLI builds, normal source HTTP/capture/worker/registered WS/receipt/action-offer checks, nine focused failure/invalidation cases with fresh recovery, malformed/idempotency/quota probes, six actual-method/fake-Prisma checks and 24 shipped-asset browser checks with inspected desktop/narrow screenshots. Synthetic adapters and earlier source variants are recorded separately; existing 390x700 clipping, real provider HTTP/TLS and native device/game/heard acceptance remain open. Independent paired review/publication is separate; older findings below are not cleared.

## S115 — 2026-10-24: paired cumulative presentation and final receipt owner

Codex implemented the coherent reader/request/game-thread adapter/panel/worker change under verified human campaign authority and the recorded exhausted-Claude UI fallback; no repeated Claude call or actual Claude pass is claimed. Existing owners and paths are retained, with purpose comments, typed plain worker state, explicit failure handling, camelCase/four spaces/same-line braces and no SDK call under the panel mutex. Cumulative transcript updates retain the row ID and immutable prefix/speaker; strict full-reply validation still requires dialogue. Existing context/view/target claims and voice-ending controls retain ownership. No UI asset/style, dependency, schema, SDK header, provider framework, file move or product test file.

Reviewed ordered audio/receipt state, exact target/speaker attribution, final unvoiced display/acknowledgement, unknown-outcome non-replay and turn-specific cleanup. External production-class/real-gateway probes use explicit manual admission/publication and synthetic output; actual-method fake-Prisma and unchanged-asset DOM/screenshots remain separate from native pixels/input/heard proof. Full exact-source builds and proportional legacy checks are recorded in campaign receipts. Outbound negotiation/server admission stay off; successful concrete structured-provider qualification remains open. Historical review findings below are not cleared.

## S114 — 2026-10-24: dormant role wire reader

Codex implemented the bounded reader slice under the existing human campaign authority after the recorded Claude quota fallback; no Claude retry or UI pass is claimed. New typed plain state and reader stay in the existing NarrationDisplay owner. Shared role-prefix validation retains the whole-reply dialogue requirement. Strict field/type/bounds, immutable-prefix/final checks and exact receipt identity keep parsing separate from output authority. RequestHandler explicitly refuses combined playback; outbound negotiation, native display/input, server admission and all UI assets remain unchanged. No schema, provider framework, dependency, file move or product test file.

Reviewed purpose comments, naming, explicit types, same-line braces/four spaces, bounded worker-local values, existing thread/output ownership and deliberate failure paths. External portable reader/real gateway corpus/native refusal checks, base/branch whole-role and existing ChatWorker receipt regressions plus full x64 Release builds are recorded separately. Native presentation/receipt settlement, DOM/screenshots and successful structured-provider worker acceptance remain pending dependent slices. Historical review findings below remain open.

## S108 — 2026-10-24: progressive failed delivery outcome

Reviewed the bounded ChatWorker receipt-list change for existing identity/fence checks, whole-list validation, explicit missing versus malformed receipt handling, allowlisted failure reasons and duplicate-ID rejection before any terminal outcome. A validated not_spoken line now reports failed delivery; all-spoken still requires final generation and every line's matching receipt. No new function, helper, endpoint, schema, dependency, UI asset, polling, product test file or game-thread operation. The eight-line list bound and worker ownership remain unchanged. Codex implementation was explicitly authorized after the recorded Claude quota failure. Actual owned worker/relay/local synthetic model/TTS and injected output evidence is external under D:/build/chim4-campaign/s108; generated WAVs and synthetic completions do not prove native or heard playback. Historical findings below remain unchanged.

## S103 — 2026-10-24: presentation availability guard

Reviewed the scoped ChatPanel diff against purpose comments, naming, same-line braces/four spaces, supported supplied SDK ABI, game-thread-only engine/Prisma work, no SDK calls under the panel mutex, exact target/session/context checks before and after SDK queries, claim ordering, explicit fenced cancellation before acceptance, existing close/worker/voice/PTT/AUTO cleanup and no automatic retry/replay. Rendering/focus release avoid an invalid SDK view. No new source functions outside a small reused local ownership predicate, UI assets, protocol/schema, dependency, polling or product test files. Baseline and corrected actual-method/real-context probes, targeted existing browser regressions and final Release artifact evidence are external under D:/build/chim4-campaign/s103. Hidden/invalid external ABI states are reproduced with a fake; forced null/zero/not-ready post-open states are fixture-only. Void InteropCall does not prove JS/pixels/heard output. Native acceptance and historical review gaps stay open; Claude quota fallback used without retry.

## S101 — 2026-10-24: compiler and Wait qualification documentation

Documentation-only review checked supported API names against pinned imports/CommonLib, clear distinction between source declarations, proposed ownership sequence and engine-unverified behavior, typed epoch/generation bounds, game-thread/VM callback ownership, error/quarantine handling and preservation of current source layout. No C++/Papyrus gameplay source, new functions, UI or test files were added. External bounded vendor compiler probes pass after including the installed assembler in a new sandbox; first failure retained. Installed tool/archive and prior inventory hashes are checked separately. Scoped diff/whitespace and publication checks apply; native/browser/backend builds are not needed for these docs. Wait remains unavailable pending actual authored records and alias lifecycle proof. Historical review findings are unchanged.

> **Guidance clarification:** The user has selected the supplied standards. New first-party code must follow them; no further naming/style decision is required. Recommendations below to seek a standards decision are superseded by root AGENTS.md. Existing-code migrations remain separate from this documentation and review pass. Mechanical counts and complexity thresholds are audit heuristics, not additional coding rules.

- **Date:** 2026-10-19
- **Reviewer:** Claude (Opus 5.5), static review only
- **Checkout:** `MonoRepo/CHIM_4`, branch `unstable`, HEAD `f36cdee`, with the working tree as found: 10 modified tracked files and 10 untracked entries, including `src/chat.*`, `src/context.*`, `src/voice.*`, `src/json_http.h`, `src/PrismaUI_API.h` and `Data/PrismaUI/`.
- **Standard:** [`coding_standards.txt`](../coding_standards.txt): general principles plus "C++ Coding Principles — Skyrim Mod DLL". Local clarifications are in [`AGENTS.md`](../AGENTS.md).
- **Evidence (outside the repo):** `D:\build\chim4-coding-standards-20261019\`: file list, `cpp_audit.py` heuristic scanner and output, header-aware refinement, and grep results.

> **This is a bounded audit, not a compliance certificate.** The plugin does not fully meet the written C++ standard. No code was changed, nothing was compiled, and the game was not launched. No dynamic, concurrency or in-game testing was done.

## 1. Scope and coverage

| Item | Value |
|---|---|
| `src/` files | 15 files, 6,619 lines |
| First-party (excluding the supplied `src/PrismaUI_API.h`, 138 lines) | 14 files, 6,481 lines |
| Mechanical checks (indentation, braces, header comment, naming, comments, threads/locks/atomics, raw `new`, `catch (...)`, SKSE task dispatch, macros, jargon, line length) | 14 / 14 first-party files (100 %) |
| Function definitions found by the heuristic scanner | 216 |
| Read in full by hand | `plugin.cpp` (1,970), `context.cpp` (315), `transport.h`, `json_http.h`, `PCH.h`: 2,398 lines |
| Read in part by hand | `transport.cpp` (worker lifecycle and receive loop), `requests.cpp` (constants, worker lifecycle, capture and presentation call sites), `voice.cpp` (helpers, SHA-256, `VoicePlayer` lifecycle, dispatch and `process` loop), `chat.cpp` (worker `run`), `chat.h`, `voice.h` and `cli.cpp` headers: about 930 lines |
| Mechanical checks only | `requests.h`, `context.h`, the rest of `requests.cpp`, `voice.cpp` and `chat.cpp` |
| Total hand-read | about 3,330 of 6,481 first-party lines (about 51 %) |

Deep execution paths read:

1. Plugin load (`SKSEPluginLoad`, `plugin.cpp:1905-1970`).
2. SKSE messages and menu/cell sinks feeding `GameContext`.
3. The bounded game-thread task runner (`run_game_task`, `plugin.cpp:295-364`) used by location capture, dialogue capture and presentation.
4. The chat panel lifecycle: Prisma listener thread → queued game-thread tasks → `ChatWorker` results.
5. Voiced playback: `VoicePlayer` worker → `GameVoiceEngine` tasks → `voice_game_start`/`voice_game_step`.
6. Start, stop and join of all five worker types.
7. `GameContext` locking and claims.
8. The `NotificationClient` receive loop and the `ContextPublisher` loop.

Not audited: `Data/PrismaUI/views/CHIM4/*` (UI, out of scope), `CMakeLists.txt` beyond reading its settings, and the vendor header's internals.

## 2. What already meets the standard (verified)

- **Game-thread affinity is explicit and respected on the paths read.**
  - Every `RE::` and PrismaUI call sits in an SKSE message handler, an event sink, or a task queued with `SKSE::GetTaskInterface()->AddTask`: `plugin.cpp:322, 919, 1017, 1308, 1324, 1848, 1862, 1878`.
  - Prisma callbacks (`on_chat_command`, `on_chat_dom_ready`, `plugin.cpp:1288-1334`) only copy bounded data and queue tasks.
  - Workers never touch engine objects.
- **Bounded game-thread waits.** `run_game_task` (`plugin.cpp:295-364`) uses a shared `TaskSlot` and a compare-and-swap handshake, so exactly one of "task ran" and "worker abandoned" wins. The worker waits at most `a_wait + kTaskGrace`, and the game thread never waits on a worker.
- **Lock discipline.**
  - Mutex scopes are short.
  - No lock is held across HTTP, Prisma or engine calls: `chat_render` copies under `g_chatMutex`, then calls `InteropCall` at `plugin.cpp:888-908`.
  - `GameContext` listeners run outside its mutex (`context.cpp:50-57, 76-83`).
  - The only nested order is `g_chatMutex` → `GameContext::_mutex` (`plugin.cpp:1472-1479`), and no reverse path was found.
- **Single-flight task queues.** `g_taskQueued`, `g_chatRenderQueued`, `g_chatCheckQueued` and `g_voicePollQueued` are flags, and `g_chatCommandsQueued` is a counter with a limit of 4 (`plugin.cpp:146, 858-860, 1302, 1600`).
- **Worker lifecycles.**
  - Each `start()` catches `std::system_error` from `std::thread`: `transport.cpp:170-177`, `requests.cpp:375-381`, `context.cpp:210-216`, `voice.cpp:488-494`, `chat.cpp:393`.
  - Each `stop()` sets the flag under the wait mutex, notifies and joins.
  - Destructors call `stop()`.
  - Copy operations are deleted on every worker class.
- **RAII.** `std::shared_ptr` is used for cross-thread tickets and slots, and `std::optional` for game-thread voice state. Raw `new` appears only for process-lifetime objects in `SKSEPluginLoad`, and that is documented (section 6).
- **No silent failures on the main paths.** Capture, presentation and voice failures become allowlisted codes (`plugin.cpp:715-726, 777-794`), and worker exceptions are logged (`requests.cpp:427`, `chat.cpp:487`, `voice.cpp:624`, `transport.cpp:298`, `context.cpp:306`).
- **Headers and sources.** Declarations are in `.h` files and implementations in `.cpp` files. `json_http.h` is internal to `chim_transport` and documented (`json_http.h:3-4`).

## 3. Confirmed violations

Each entry gives the standard text, the evidence and its extent.

### 3.1 Indentation uses tabs (formatting; all files)

- **Standard:** "Use four spaces per indentation level. Never mix tabs and spaces."
- **Evidence:** all 14 first-party files indent with tabs only, with 0 space-indented lines. For example, `plugin.cpp` has 1,825 tab-indented lines and `chat.cpp` 699. `CMakeLists.txt` also uses tabs. Tabs and spaces are never mixed, so the "never mix" part is met.

> **Status 2026-10-19 (Batch 2, section 11):** resolved for the 14 first-party `src` files, which now have 0 tab characters. `CMakeLists.txt` was outside the batch and still uses tabs.

### 3.2 Function and class braces are on their own line (formatting)

- **Standard:** "Place opening braces on the same line for classes, methods, and control structures, following the project's PHP-style formatting."
- **Evidence:** 216 of 216 function definitions found open the brace on the next line, for example `plugin.cpp:62-63` (`trim`) and `transport.cpp:144-145`. Every class and struct does the same, for example `plugin.cpp:191-192` (`MenuSink`) and `chat.h:125-126` (`ChatWorker`). Control statements already comply (`plugin.cpp:65`).

> **Status 2026-10-19 (Batch 2, section 11):** resolved. Function, class, struct, enum and namespace braces and the one `case` label now open on the header line. The 43 remaining lone `{` lines are inner scope blocks, such as lock scopes, not headers.

### 3.3 Naming does not follow the written convention (naming; whole codebase)

- **Standard:** "PascalCase for classes and types, camelCase for methods and variables, and UPPER_SNAKE_CASE for constants and macros."
- **Evidence:**
  - Classes and types comply.
  - The scanner found 154 snake_case functions and methods, and 0 camelCase, for example `read_config` (`plugin.cpp:81`), `run_game_task` (`:310`), `ChatWorker::wait_cancelled` (`chat.h:165`) and `GameContext::claim_presentation` (`context.cpp:153`).
  - Constants use `kName`, for example `plugin.cpp:40-53` and `requests.cpp:23-47`.
  - Parameters use `a_` prefixes, members `_name`, and globals `g_name`.
  - Local variables already use camelCase (`urlSet`, `turnRevision`).
- **Context:** this is the established CommonLibSSE ecosystem style, so it conflicts with the written standard's naming rule and with "Respect Existing Conventions". **The user needs to decide which convention wins.** Until then, do not rename (see AGENTS.md).
- Engine-required names such as `ProcessEvent` (`plugin.cpp:194, 218, 1521`) and `SKSEPluginLoad` are exempt.

> **Status 2026-10-19 (Batch 2):** still open. Batch 2 renamed nothing, as instructed. The standard is already chosen (see the guidance clarification at the top); the migration of internal names is a later, separate batch.
>
> **Status 2026-10-19 (Batch 3):** partly resolved. Functions and methods are now camelCase, and constants and enumerators are UPPER_SNAKE_CASE (section 12). Parameters (`a_`), members (`_name`) and globals (`g_name`) are still open. The line references above are historical and point at the original names.
>
> **Status 2026-10-19 (Batch 4):** resolved for first-party code, pending independent review. All 190 `a_`, `_name` and `g_name` variables are now camelCase with a readable prefix: `argName`, `memberName` and `globalName` (section 13).

### 3.4 Files do not begin with a purpose comment (documentation; 11 of 14 files)

- **Standard:** "Every source file must begin with a comment describing its purpose."
- **Evidence:** `chat.cpp`, `chat.h`, `context.cpp`, `context.h`, `plugin.cpp`, `requests.cpp`, `requests.h`, `transport.cpp`, `transport.h`, `voice.cpp` and `voice.h` all start with `#include` or with `#pragma once` followed by `#include`. Compliant files: `cli.cpp:1-7`, `PCH.h:3-7` and `json_http.h:3-4`.

> **Status 2026-10-19 (Batch 2, section 11):** resolved. All 14 files now begin with a purpose comment. In `PCH.h` and `json_http.h` the existing comment was moved above `#pragma once`.

### 3.5 Methods without the required comments (documentation; 76 + 16)

- **Standard:** "Every method must include at least one comment line; complex methods must include at least two."
- **Evidence:** the scanner found 124 definitions with no adjacent comment. 48 of those are documented at their header declaration; the header-aware refinement allows for this. That leaves **76 with no comment at the definition or the declaration**. Another **16 complex functions** (more than 25 lines or 6 or more branches) have only one comment line.
- **Hand-checked examples:**
  - `plugin.cpp:230` `register_event_sinks()`;
  - `plugin.cpp:1131` `chat_toggle()`;
  - `plugin.cpp:1317` `on_chat_dom_ready()`;
  - `plugin.cpp:1642` `voice_log()`;
  - `plugin.cpp:62/72` `trim()`/`lower()`;
  - `voice.cpp:603` `VoicePlayer::run()` (38 lines);
  - `voice.cpp:103` `sha256_block()` (39 lines);
  - `requests.cpp:412` `RequestHandler::run()`.
- **Complex with one comment line:** `requests.cpp:676` `answer_location_query()` (52 lines), `voice.cpp:712` `fetch()` (68 lines), `voice.cpp:852` `report()` (44 lines) and `chat.cpp:706` `send_cancel()` (43 lines).
- The full lists are `plugin-cpp-audit.txt` and `plugin-cpp-nocomment-refined.txt`.

> **Status 2026-10-19 (Batch 2, section 11):** resolved by the Batch 2 audit heuristic. All 238 definitions it finds have at least one intent comment line directly above them, and all 51 complex definitions have at least two. Section 11.4 describes the heuristic and its limits.

### 3.6 Banned jargon in comments (readability; 2 lines)

- **Standard:** "Avoid unnecessary technical jargon in comments." The general principles name "contracts".
- **Evidence:** `chat.h:26` ("Bounds of the chat view contract") and `voice.h:20` ("the server's speech contract").
- **Advisory:** the stage tags at `requests.cpp:586, 729, 853, 989` ("S5a", "S5b/S5c", "S6", "S7") are cross-references to docs, not violations.

> **Status 2026-10-19 (Batch 2, section 11):** resolved. Both lines were reworded. Three more jargon words in comments were also reworded: "consumes" (twice) and "coalesced" in `context.h`, and "Idempotent" in `requests.cpp`. Stage tags and the domain term "fence" were kept.

### 3.7 Class-based architecture, separation and folder structure (architecture; `plugin.cpp`)

- **Standard:**
  - "Organize code around classes with clear responsibilities."
  - "Separate shared infrastructure, Skyrim/game integration, and individual features."
  - The folder structure guideline (`core/`, `skyrim/`, `features/…`).
- **Evidence:**
  - `plugin.cpp` (1,970 lines) holds INI parsing, load and menu tracking, the game-thread task runner, location and dialogue capture, presentation, the whole chat panel, voiced playback and the plugin entry point.
  - These are mostly free functions in an anonymous namespace, with about 25 namespace-scope globals (`plugin.cpp:140-149, 161, 850-862, 1599-1601`).
  - The portable library side is already class-based and well separated: `GameContext`, `ContextPublisher`, `RequestHandler`, `ChatWorker`, `VoicePlayer`, `NotificationClient`, `Log`.
  - `src/` is flat.
- **Architecture-preserving decision:** moving files or splitting `plugin.cpp` is a structural migration. The parent AGENTS.md forbids relocation in ordinary changes. A design proposal should come first (section 7).

### 3.8 Silently ignored errors (error handling; 3 sites, plus 4 quiet flag resets)

- **Standard:** "Handle failures … deliberately. Do not silently ignore errors."
- **Empty catch blocks:**
  - `plugin.cpp:1332-1333`: `on_chat_dom_ready`, `catch (...) {}`;
  - `plugin.cpp:1889-1890`: `GameVoiceEngine::ended`, `catch (...) {}`;
  - `voice.cpp:631-632`: `catch (const std::exception&) {}` around the delivery report in the worker's error path.
- **Flag or counter reset without a log line:** `plugin.cpp:923-925, 1021-1023, 1312-1314, 1866-1868`.

  These keep the single-flight state correct, so they are deliberate but not observable. See hazard HC1.

> **Status 2026-10-19 (Batch 1, section 10):** the two `plugin.cpp` empty catch blocks and the four quiet flag resets are resolved. The `voice.cpp:631-632` empty catch is **not** resolved; it was outside the batch's `plugin.cpp` scope. The line numbers above are historical.
>
> **Status 2026-10-19 (Batch 2, section 11.1):** the `voice.cpp` empty catch is resolved. It now logs `voice_delivery_report_failed`, and the log write has its own guard so `_engine.ended` and the active-slot release still run.

## 4. Concrete hazards found

| # | Severity | Hazard | Evidence |
|---|---|---|---|
| HC1 | Low (needs an allocation failure in `AddTask`) | If `AddTask` throws in `GameVoiceEngine::ended`, `chat_voice_ended` and `GameContext::end_voice` never run. The chat panel keeps `voiceTurn`/`activeTurn`, so Send stays disabled ("Speaking…") until the panel is closed. The same failure in `on_chat_dom_ready` leaves the panel at "still loading" for the session. Neither failure is logged. | `plugin.cpp:1871-1891`, `1317-1334`, `1442-1465` |
| HC2 | Uncertain | Worker thread loops catch only `std::exception`. A non-standard exception would escape the thread and call `std::terminate`, crashing the game. The dependencies used (cpp-httplib, nlohmann/json, the standard library) throw `std::exception` types, so this was not observed. | `requests.cpp:427`, `chat.cpp:487`, `voice.cpp:624`, `transport.cpp:298`, `context.cpp:306` |
| HC3 | Uncertain (complexity) | A hand-written SHA-256 (about 90 lines) verifies downloaded speech audio. It keeps `chim_transport` dependency-free and portable, consistent with TLS being disabled in `CMakeLists.txt`. However, no known-answer test vectors were found in the repository, and a defect would reject every voiced reply as `invalid_audio`. | `voice.cpp:87-141, 291-322` |

No data race, lock inversion or game-thread violation was found on the paths read.

> **Status 2026-10-19 (Batch 1, section 10):** HC1 is resolved in code and built, but not exercised at runtime. HC3 is resolved by verification: the existing implementation matched known-answer vectors, so no code changed. HC2 remains an uncertain risk; no change was made.

> **Status 2026-10-19 (Batch A, section 14):** HC2 is resolved in code, built and exercised by a scratch failure-injection probe. Every worker thread entry and per-item error path now catches all C++ exceptions. The thread-entry guards themselves were not exercised (see 14.3).

## 5. Uncertain risks and advisory notes (not counted as violations)

- **Game-thread-only globals.** `g_lastCell`, `g_chatView`, `g_chatDomReady`, `g_chatFocused`, `g_chatSessionCounter`, `g_chatMissingLogged` and `g_activeVoice` (`plugin.cpp:144, 853-861, 1599`) are plain non-atomic globals annotated "game thread". Every access read stays on the game thread. Keep the annotations; `g_chatMissingLogged` (`:856`) lacks one.
- **`requests` and chat objects.** These are created and then dropped without being destroyed when their `start()` fails (`plugin.cpp:1942-1960`). That is consistent with the process-lifetime design, but chat-worker start failure is only visible indirectly, through `worker=0` in the `chat_view_created` log line.
- **Line length.** 183 lines exceed 120 columns when a tab counts as 4 columns. The standard sets no hard limit.

## 6. Architecture-preserving decisions made in this pass

- Nothing in the code was changed. All pre-existing modified and untracked work was left exactly as found.
- **Vendor header.** `src/PrismaUI_API.h` is the supplied PrismaUI modder SDK header. It is excluded from the style findings and must not be renamed or reformatted. The `GetModuleHandle` macro shim around its include (`plugin.cpp:9-19`) keeps it unmodified.
- **Process-lifetime singletons.** These are created with `new` in `SKSEPluginLoad` and never destroyed (`plugin.cpp:1900-1904, 1914-1965`), which is recorded as a deliberate exception to "Prefer RAII". SKSE has no unload, and joining threads in DLL static destructors would run under the loader lock.
- **External names are exempt.** Engine, SKSE, PrismaUI, httplib and JSON API names, wire fields, routes, INI keys and JavaScript interop names are not renamed for style.
- **Not recommended as drive-by work.** The CommonLibSSE naming style, tab indentation, own-line braces and the flat `src/` layout are not to be changed without a decision and approval from the user (AGENTS.md).

## 7. Prioritised follow-up batches

Keep each batch small and build the correct target. Do not commit DLLs.

1. **Error visibility (3.8, HC1).**
   - Replace the three empty catch blocks with a log line and an explicit fallback. For example, in `GameVoiceEngine::ended`, record the failure. A game-thread fallback is not possible when `AddTask` itself failed, so the fallback should be designed rather than guessed.
   - Add log lines to the four quiet flag resets.
2. **File headers (3.4).** Add a purpose comment at the top of the 11 files.
3. **Method comments (3.5).** Start with the 16 complex single-comment functions and the 76 uncommented definitions, one file per change: `requests.cpp`, `voice.cpp`, `chat.cpp`, `context.cpp`, `transport.cpp`, `plugin.cpp`.
4. **Jargon (3.6).** Reword `chat.h:26` and `voice.h:20`.
5. **Robustness checks (HC2, HC3).** Consider a final `catch (...)` with logging in each worker loop, and add SHA-256 known-answer vectors to `chim_probe` or a small existing check. The parent AGENTS.md test-code policy applies; ask before adding a harness.
6. **Needs a user decision or approval first:**
   - which naming convention wins (3.3);
   - a formatting-only change for tabs to four spaces and same-line braces (3.1, 3.2), ideally with a `.clang-format` agreed beforehand;
   - a design proposal to split `plugin.cpp` into game-integration and feature classes (for example a load-state tracker, a game task runner, a chat panel and a voice presenter) and any folder restructuring (3.7).

## 8. Checks run

- Mechanical scans of all `src/` files: tab and space indentation, brace placement, `namespace` usage, class and struct declarations, thread, mutex, atomic and condition-variable usage, raw `new`/`delete`, `catch (...)`, SKSE task dispatch, macros, jargon, stage tags and line length.
- `cpp_audit.py`: a heuristic finder for function definitions, comments and naming, with a header-aware refinement for comments.
- A manual read of the files and paths listed in section 1.
- **Not run:** no CMake configure or build. It would fetch pinned dependencies through FetchContent, which this pass was not permitted to do. No compiler warnings, `chim_probe` runs, game launch or in-game checks.

## 9. Limitations

- Static review only. Thread-safety conclusions come from reading code, not from running it under load or with a race detector. No game-thread behaviour was observed in game.
- The C++ scanner is regex-based. Counts are approximate, and some declarations may be documented in ways it does not detect. Representative entries were checked by hand.
- About 49 % of first-party lines (mainly `requests.cpp`, `voice.cpp`, `chat.cpp`, `requests.h` and `context.h`) were covered only by mechanical scans. Further gaps may exist there.
- The working tree is a moving target. Line numbers refer to the state on 2026-10-19 described at the top.

## 10. Batch 1 — C++ error visibility and enqueue recovery (2026-10-19)

Sections 1–9 above are the original audit. They are kept unchanged as historical evidence, apart from the dated status notes in 3.8 and section 4.

- **Implementer:** Claude (Opus 5.5). **Independent review: PASS (2026-10-19)**, recorded in `plugin-b1-review.json`. It found no blocking issue and made two low-severity documentation notes, both fixed in 10.1, 10.3 and 10.4 during Batch 2. Its optional simplification (dropping the `voiceEndsDeferred` flag) was not adopted.
- **Scope:** only `src/plugin.cpp` changed (175 changed diff lines). Every other file is byte-identical to the pre-batch snapshot; this was checked with SHA-256.
- **Not touched:** formatting, naming, other files, and pre-existing dirty work.
- **Evidence:** `D:\build\chim4-standards-fixes-20261019\`:
  - `plugin-before/` and `b1-pre-edit-sha256.txt`: the baseline;
  - `b1-plugin.diff`;
  - `b1-configure.log`, `b1-build.log` and `b1-build-final.log`;
  - `b1-artifacts-sha256.txt`;
  - `b1-sha256-probe/`;
  - `b1-cli-*`.

### 10.1 What changed (line numbers are after the batch)

- **`logEnqueueFailure`** (`plugin.cpp:160`):
  - A `noexcept` helper called from every `catch` block that follows a failed `AddTask`.
  - It advances an atomic failure counter and writes `event=game_task_enqueue_failed task=<name> failures=<n>`.
  - It logs the first 16 failures and then every 1024th, so a lasting failure cannot flood the log.
  - The log write sits inside its own `catch (...)` with a comment, because writing the log can fail for the same reason (out of memory). This is the only remaining catch-all without a log line, and the exception is deliberate.
- **Quiet flag and counter resets now logged:**
  - `run_game_task` (`game_task`);
  - `chat_request_render` (`chat_render`);
  - `chat_on_context_changed` (`chat_context_check`);
  - `on_chat_command` (`chat_command`);
  - `GameVoiceEngine::poll` (`voice_poll`);
  - `GameVoiceEngine::start` (`voice_start`). It already reported `false`, so the worker settles the ticket as `playback_failed`; the cause is now logged as well.
- **Owed render and owed context check:**
  - A failed render or context-check task sets an atomic "owed" flag, as does a dropped chat command.
  - A dropped command is not replayed. The page keeps the draft until its 2.5 s submit guard expires, and the owed render then resynchronises the page.
- **DOM-ready (`on_chat_dom_ready`, `plugin.cpp:1385`):**
  - The task body moved, unchanged, into `chatDomReady()` (`:1374`).
  - On enqueue failure, or with no task interface, the Prisma thread only stores the view ID in an atomic and logs the failure. It calls no Prisma or game API.
  - The game thread applies it later. It still marks only the current view, and only once.
- **Voice-ended (`GameVoiceEngine::ended`, `plugin.cpp:1987`):**
  - The task body moved, unchanged, into `voiceGameEnded()` (`:1915`).
  - On enqueue failure, the worker calls `voiceDeferEnd()` (`:1931`). That function copies the `shared_ptr` into a fixed array of `MAX_DEFERRED_VOICE_ENDS = 8` under `deferredVoiceMutex`, so storing a ticket never allocates.
  - The worker never calls `end_voice`, `chat_voice_ended` or any handle API, and it never reports the deferred work as done.
  - When the array is full, the oldest ticket is dropped. The drop is logged as `voice_ended_oldest_dropped`, but only through `logEnqueueFailure`'s shared rate limit: the first 16 enqueue failures of any task, then every 1024th. Under sustained failures, a drop can therefore go unlogged.
- **`runDeferredGameWork()`** (`plugin.cpp:2011`), game thread only:
  - It applies the deferred DOM-ready, then the deferred voice endings in order (each logged as `voice_end_recovered`), then the owed context check, then the owed render.
  - It runs at four points:
    - the start of every `MenuOpenCloseEvent` (`:228`);
    - the chat key (`:1181`);
    - every chat command (`:1309`);
    - every queued voice-ended task (`:1997`), before that task's own ticket.
  - `chat_toggle` reads the open state *before* the deferred work runs, so a deferred context check that closes the panel is not followed by the key press reopening it.

### 10.2 Checklist

| # | Check | Result |
|---|---|---|
| 1 | The empty `catch` blocks in `on_chat_dom_ready` and `GameVoiceEngine::ended` are replaced with logging and recovery | Done (code review, build) |
| 2 | The four quiet resets from 3.8, plus `run_game_task` and `voice_start`, log through `logEnqueueFailure` | Done; all six names were found as strings in the built `chim.dll` |
| 3 | No game or UI API is called from a worker or the Prisma thread on any new path | Done (code review): the failure paths only touch atomics, a mutex-guarded array and the log |
| 4 | Deferred voice cleanup never clears a newer turn or session | Done (code review): `voiceGameEnded` is the unchanged body. `chat_voice_ended` requires `session != 0 && voiceTurn == turnId`, and `GameContext::end_voice` clears only an exact `turnRevision` match (`context.cpp:186-191`) |
| 5 | Queued work is never reported as successful when it was not | Done: a deferral is logged as a failure, and recovery is logged separately as `voice_end_recovered` |
| 6 | Recovery storage is bounded and needs no allocation | Done: a fixed 8-slot array and atomics |
| 7 | Re-entrancy | Done (code review): `runDeferredGameWork` takes the array under the lock, then works on a local copy. `voice_game_step` does not call it, so the existing reads of `g_activeVoice` there and in `voice_game_start` cannot be invalidated by a nested drain |
| 8 | UI behaviour and layout are unchanged | Done: no `Data/PrismaUI` file changed, and the render snapshot format is unchanged |
| 9 | `chim` builds as x64 Release with the existing offline dependencies | Done, exit 0, 0 warnings, 0 errors. `chim.dll` is PE32+ x86-64, SHA-256 `1b25858c…cacd1a`. `plugin.obj` (11:13:17) is newer than the final `plugin.cpp` (11:13:05) |
| 10 | `chim_probe` builds (`/W4`) | Done, 0 warnings |
| 11 | Existing CLI checks | Done:<br>- `chim_probe` with no arguments prints usage and exits with 2;<br>- a 3 s run against closed loopback port 9 logs a bounded connect, retry and fail, then all three workers stop, `stop_ms=1994`, exit 0 |
| 12 | SHA-256 (HC3) known answers | Done with a scratch probe outside the repository, linked against the built `chim_transport.lib`:<br>- 5/5 FIPS 180-2 / NIST vectors pass (0, 3, 56 and 112 bytes, and 1,000,000 × `a`);<br>- digests for all 201 lengths from 0 to 200 bytes, which cover every padding edge (55/56/63/64/119/120/127/128), are identical to Python `hashlib`.<br>No permanent harness was added |
| 13 | No deploy, no DLL copy, no game launch, no commit | Done. The build output stays only under `D:\build\chim4-standards-fixes-20261019\b1-plugin-build` |

### 10.3 Proof limits

- **The new failure paths were not executed.** They need `AddTask` to throw, which in practice means out of memory. They are verified only by review and compilation.
- No fault-injection harness was added, following the parent AGENTS.md test-code policy.
- `chim_probe` does not link `plugin.cpp`, so the CLI checks show only that the shared transport library is unaffected.
- No in-game, PrismaUI or game-thread behaviour was observed. Skyrim was not launched.
- **Recovery is event-driven, not timed.** Owed work runs only at the next menu event, chat key press, chat command or successful voice-ended task. There is no time bound: if none of those happens, the recovery waits. In practice the chat key and Cancel both trigger it.

### 10.4 Unresolved after Batch 1

- **`voice.cpp:631-632`:** `catch (const std::exception&) {}` around the error-path delivery report. This is outside this batch's `plugin.cpp` scope. The fix would add a log line; note that `report()` may already log internally, which was not checked. **Resolved in Batch 2 (11.1).** `report()` logs only when it returns, not when it throws.
- **HC2: worker catch-all, still an uncertain risk, no change made.**
  - No concrete source of non-`std::exception` throws was found in the dependencies used.
  - A `catch (...)` would also have to handle a second throw from its own error path. In `VoicePlayer::run`, for example, `_log.write` and `_engine.ended` could throw inside the handler.
  - That makes it a five-file change that cannot be proved by testing, rather than a bounded improvement. Revisit this if a non-standard throw source is found.
- **Overflow of deferred voice endings:**
  - Overflow needs nine `ended` enqueue failures with no menu event, chat key press, chat command or successful voice-ended task in between.
  - If it happens, the oldest ending is dropped. The drop is logged subject to the shared rate limit (see 10.1).
  - If that ending was the open chat panel's voice turn, the panel stays at "Speaking…" until it is closed. Closing clears `voiceTurn` and calls `voice_stop_turn`.
- **Delay before recovery:** recovery waits for the next of the four call points, with no time bound. Until then, a stuck panel stays as it was, but no stale output can be shown, because presentation keeps its own fence checks.
- **Null task interface:** the `if (!tasks) return;` early exits in `chat_request_render`, `chat_on_context_changed`, `on_chat_command`, `poll` and `run_game_task` remain unlogged. `SKSE::GetTaskInterface()` is non-null after `SKSE::Init`, so these exits are not expected to be reached. `on_chat_dom_ready` and `ended` now defer in this case.
- **Not in scope for this batch:** sections 3.1–3.7 (formatting, naming, file headers, method comments, jargon and architecture). Following CHIM_4/AGENTS.md, the new identifiers use the standard's naming: camelCase functions and variables (`logEnqueueFailure`, `runDeferredGameWork`, `chatDomReady`, `voiceGameEnded`, `voiceDeferEnd`, `chatRenderOwed`, …) and an UPPER_SNAKE_CASE constant (`MAX_DEFERRED_VOICE_ENDS`). The new functions also open their braces on the same line. Existing identifiers they touch, such as `on_chat_dom_ready`, `a_ticket` and `g_*`, were not renamed.
- **Justified exception, indentation:** the new lines use tabs. Four-space indentation inside this tab-indented file would break the standard's "never mix tabs and spaces" rule, and the file-wide conversion belongs to the formatting batch listed in 3.1.
  - **Batch 2 update:** resolved by the file-wide conversion in section 11.

## 11. Batch 2 — `voice.cpp` catch fix, then documentation and formatting (2026-10-19)

- **Implementer:** Claude (Opus 5.5), without subagents. **Independent review: not yet done.**
- **Scope:** the 14 first-party `src` files.
  - The supplied `src/PrismaUI_API.h` is excluded and byte-identical (SHA-256 `2b449bc0…09b`).
  - The only code change is the `voice.cpp` catch fix (11.1). Every other change is whitespace or comments, which the token checks in 11.3 confirm.
- **Not touched:** names, the architecture, file locations, `CMakeLists.txt`, `Data/`, other docs, and Git state (no commit, stash, branch or reset).
  - Pre-existing work in progress was preserved; the pre-batch tree is in `plugin-b2-before/`.
  - `git status --short` is unchanged except that the tracked, previously clean `src/PCH.h` is now listed as modified.
- **Evidence:** `D:\build\chim4-standards-fixes-20261019\`:
  - `plugin-b2-before/`, `plugin-b2-pre-edit-sha256.txt`, `plugin-b2-status-before.txt`: the baseline;
  - `plugin-b2a-catch.diff`, `plugin-b2a-after/`, `plugin-b2a-build.log`, `plugin-b2a-catch-probe/`: sub-batch A;
  - `plugin-b2-g{1,2,3}-format.txt`, `-spec.txt`, `-tokcmp.txt`, `-audit.txt`, `-build.log`, `.diff` and `-after/`: one set per group;
  - `plugin-b2-final-tokcmp.txt`, `plugin-b2-tokcmp-negative-control.txt`, `plugin-b2-audit-before.txt`, `plugin-b2-audit-after.txt`;
  - `plugin-b2-artifacts-sha256.txt`, `plugin-b2-artifacts-pe.txt`, `plugin-b2-cli-*`, `plugin-b2-status-after.txt`;
  - `plugin-b2-tools/`: the lexer, formatter, token comparer, comment inserter, case-block dedent and audit scripts.

### 11.1 Sub-batch A: the delivery-report catch in `VoicePlayer::run`

- **Before:** in the worker's error path, `catch (const std::exception&) {}` swallowed an exception thrown by `report()`.
  - `report()` logs each outcome only when it returns, so a throw (for example from building the HTTP client) left no trace.
- **After:** the handler logs `voice_delivery_report_failed speech_id=… what=…`.
  - That log write has its own `try`/`catch (const std::exception&)` with a comment, because `Log::write` can only throw standard exceptions (allocation or mutex).
  - If logging fails too, control still reaches `_engine.ended(ticket)` and the `_active.reset()` cleanup.
- **Kept narrow, as instructed:**
  - No worker catch-all was added or changed (HC2).
  - The catch-clause count went from 29 to 30; the one new clause is this guard.
- **Proof (portable, no game):** a scratch probe outside the repository, `plugin-b2a-catch-probe/`, linked against the built `chim_transport.lib`.
  - It dispatches one job to a `VoicePlayer` whose API base is `ftp://127.0.0.1:9`. The httplib client constructor throws `std::invalid_argument` for that scheme, so `fetch()` throws into the error path and `report()` then throws a second time.
  - **Result: PASS.** The log shows `voice_worker_error` and then `voice_delivery_report_failed`, and the stub engine received exactly one `ended()`. It passed again against the final group 3 build.
  - **Negative control:** the same probe compiled against the pre-batch `voice.cpp` FAILS. It logs only `voice_worker_error`, which confirms the earlier failure was silent.
- **Not executed:** the second guard (the log write itself throwing). Forcing it would need allocation-failure injection; it is verified by review and compilation only.

### 11.2 Sub-batches B–D: documentation and format, one group at a time

Each group was processed in four steps:

1. The mechanical formatter: leading tabs become four spaces, and a lone `{` joins its function, class, struct, enum, namespace or `case` header.
2. A token comparison against the post-fix snapshot.
3. Hand-written comments, inserted by anchor from a spec file, plus a few hand edits.
4. A second token comparison, the audit, and a build.

| Group | Files | Braces joined | Comment and blank lines inserted | Tokens | Build |
|---|---|---|---|---|---|
| 1 | `transport.h/.cpp`, `context.h/.cpp`, `requests.h/.cpp` | 115 | 151 | 6/6 identical | exit 0, no warning lines |
| 2 | `chat.h/.cpp`, `voice.h/.cpp` | 100 | 155 | 4/4 identical | exit 0, no warning lines |
| 3 | `plugin.cpp`, `cli.cpp`, `PCH.h`, `json_http.h` | 86 | 69 | 4/4 identical | exit 0, no warning lines |

- **Comment-only lines:** across the 14 files, these went from 674 to 1,045.
- **Hand edits as well as the inserted comments:**
  - jargon rewording (see 3.6);
  - a whitespace-only dedent of the one joined `case …: {` block in `transport.cpp`;
  - the purpose comments of `PCH.h` and `json_http.h`, moved above `#pragma once`;
  - a misplaced comment: the four lines describing `present_chat()` sat above `chat_owns_voice()`. They were moved to `present_chat()`, and `chat_owns_voice()` got its own accurate comment.

### 11.3 Checklist

| # | Check | Result |
|---|---|---|
| 1 | A report failure in the error path is observable, and a logging failure cannot skip `_engine.ended` or the cleanup | Done: build, fault-injection probe PASS, negative control FAIL as expected |
| 2 | No broad worker catch-all change | Done: only the inner handler changed |
| 3 | Every file begins with a purpose comment | Done: 14/14 (audit) |
| 4 | Every method has an intent comment at its definition; complex ones (more than 25 lines or 6+ branches) have at least two | Done: 238/238 definitions and 51/51 complex ones (audit). This includes constructors, destructors, private helpers, inline header methods and event-sink overrides. All 14 files were read in full in this batch |
| 5 | Header declarations are documented | Done: every function declaration in a header has a comment directly above it, or sits in a group headed by one. The audit lists the grouped cases as notes |
| 6 | Jargon removed without altering literals | Done: no comment contains contract(s), consumer(s), producer(s), idempotent or coalesced. Token checks show every string literal unchanged |
| 7 | Four-space indentation | Done: 0 tab characters in the 14 files. The 32 lines whose indentation is not a multiple of four are continuation lines aligned to an earlier token, not indentation levels |
| 8 | Same-line braces | Done: 301 braces joined. The 43 remaining lone `{` lines are inner scope blocks, not headers |
| 9 | Token equivalence, ignoring whitespace and comments, per group and for the final tree | Done: 14/14 identical to `plugin-b2a-after/`. Against `plugin-b2-before/`, only `voice.cpp` differs (the catch fix) |
| 10 | The token checker can detect changes | Done: four negative controls (a string literal, a brace moved into a comment, a preprocessor directive, a number) each reported DIFF and exit 1 |
| 11 | String, raw-string and preprocessor semantics | Done: literals and directives compare exactly. There are no raw strings in these files. The only directive whitespace change is `#<tab>define` to `#    define` |
| 12 | Line endings and encoding | Done: each file keeps its own endings (9 CRLF, 5 LF); no BOM and no trailing whitespace |
| 13 | No renames, moves or new product code beyond the catch fix | Done (token checks) |
| 14 | Builds after each group, offline, with the existing dependencies | Done: four builds of `chim` and `chim_probe` in `b1-plugin-build`, each exit 0 with no warning or error lines. The final `chim.dll` is PE32+ x86-64, SHA-256 `1d65df41…6baa7c`, and newer than every source file |
| 15 | Existing CLI checks | Done:<br>- `chim_probe` with no arguments exits with 2;<br>- a 3 s run against closed port 9 connects, fails and retries within bounds, then stops all three workers with `stop_ms=1988` and exit 0 |
| 16 | No deploy, DLL copy, game launch, live service, commit or other Git change | Done |

### 11.4 Coding standards check

- **Rules checked:**
  - purpose comments for files and methods (one line, or two for complex methods);
  - comments that explain intent in plain English;
  - jargon;
  - four-space indentation with no tabs;
  - same-line braces;
  - explicit error handling (11.1);
  - thread safety: the only code change runs on the voice worker, takes no new lock, and touches only the log and the already-shared ticket;
  - no renames or moves.
- **How:**
  - `plugin-b2-tools/audit.py` is a token-based heuristic. It finds function definitions outside function bodies, counts comment lines directly above each (section dividers do not count), and flags complexity.
  - Its counts support a hand review but do not judge comment quality. The comments themselves were written by hand after reading each function.
  - The audit's classifier needed two fixes during the batch, both recorded in the script: brace-initialised members and `= {}` default arguments had been counted as functions.
- **Remaining violations and justified exceptions:**
  - **Naming (3.3): open.** Functions remain snake_case, constants `kName`, parameters `a_`, members `_name` and globals `g_name`. `plugin.cpp` now mixes these with Batch 1's camelCase identifiers. No renames were allowed in this batch.
  - **Architecture and folders (3.7): open**, unchanged.
  - **Comment-only catch handlers: two remain, both deliberate.** One is the `catch (...)` in `logEnqueueFailure` (Batch 1). The other is the new inner guard in `VoicePlayer::run`. Each one's comment explains why nothing further can be recorded.
  - **HC2: open.** In the same `VoicePlayer::run` handler, the first `_log.write("voice_worker_error", …)` and the following ticket and `poll()` calls are still unguarded, as before. If one of them throws, the exception leaves the worker thread. Fixing that is the worker catch-all change this batch excluded.
  - **Continuation alignment:** the 32 aligned continuation lines are kept, as noted in 11.3.

### 11.5 Proof limits

- **Builds:** a successful build only shows the code compiles. Token equivalence shows that formatting and comments did not change the compiled input apart from 11.1.
- **Runtime:** none of the game-thread paths ran. No in-game, PrismaUI or SKSE behaviour was observed, and Skyrim was not launched.
- **The probe:** the catch-fix probe used a deliberately invalid scheme to force the throw. A real-world throw from `report()` (for example out of memory) was not reproduced.
- **The audit:** it is a heuristic. It does not see lambdas (not methods), and it cannot judge whether a comment is accurate. Comment accuracy rests on the hand review in this batch, which an independent reviewer should repeat.

### 11.6 Open issues after Batch 2

- **Recorded gaps, not changed:**
  - the naming migration (3.3);
  - the architecture and folder proposal (3.7);
  - HC2 (see 11.4);
  - the unlogged `if (!tasks) return;` exits (10.4);
  - the deferred-voice overflow and event-driven recovery, now documented accurately (10.1, 10.3).
- **`CMakeLists.txt`:** it still uses tabs. It was outside this batch's `src` scope.
- **`.clang-format`:** the repository has none, so later edits can drift from the new layout. Adding one needs the user's approval.
- **`src/PCH.h`:** the tracked file now shows as modified. Git warns that this checkout converts its LF endings to CRLF the next time Git touches the file (`core.autocrlf`); this is pre-existing configuration, not a content change.
- **Independent review of Batch 2:** still to do. It should cover the catch fix, the comment accuracy and the evidence above.

> **Update (Batch 3):** the independent review of Batch 2 passed (`plugin-b2-review.json`). Batch 3 corrected its three non-blocking comment notes (12.3).

## 12. Batch 3 — internal naming, groups 1 and 3 (2026-10-19)

- **Scope:** the 14 first-party files in `src/`. `PrismaUI_API.h` is byte-identical (SHA-256 `2b449bc0…b37`). Nothing was moved, no behaviour or architecture changed, and nothing was committed, deployed or run in game.
- **Evidence:** `D:\build\chim4-standards-fixes-20261019\plugin-b3*`. It holds the snapshots, the explicit old→new mappings (`plugin-b3-g1-mapping.tsv`, `plugin-b3-g3-mapping.tsv`), the rename logs, the diffs, the build logs and the scripts in `plugin-b3-tools/`. No helper was added to the repository.
- **Independent review:** passed on 2026-10-19 (`plugin-b3-review.json`). It raised two minor documentation findings; both were fixed in Batch 4 (13.3).
- **Sections 1–11 are historical.** Their line numbers and identifiers describe the code before this batch.

### 12.1 What was renamed

- **Group 1, functions and methods (150 names):** snake_case became camelCase, for example `run_game_task` → `runGameTask`, `GameContext::claim_presentation` → `claimPresentation` and `Log::is_open` → `isOpen`. Every caller and comment reference was updated.
- **Group 3, constants and enumerators (113 names):** `kName` became UPPER_SNAKE_CASE, for example `kMaxChatLines` → `MAX_CHAT_LINES`, `TaskStatus::kDone` → `DONE` and `kSha256K` → `SHA256_K`.
- **Unchanged on purpose:**
  - external and SDK names, such as `std::ofstream::is_open` (`_file.is_open()`), `RE::BSEventNotifyControl::kContinue`, the `RE::`/`SKSE::` enumerators, and nlohmann and httplib methods;
  - required overrides and entry points (`ProcessEvent`, `SKSEPluginLoad`);
  - every string literal, so JSON keys, log event names, URLs, wire fields and the PrismaUI JavaScript function names are unchanged.

### 12.2 Method

- **Inventory:** a lexer pass listed every identifier token that is snake_case or uses `a_`, `_`, `g_` or `k` naming. External names were excluded by hand after checking their declarations.
- **Renaming:** a token-aware script renamed identifier tokens only. Strings, characters and directives were never edited. Occurrences behind an external qualifier (`RE::`, `SKSE::`, `std::`, `nlohmann::`, …) were skipped, as was one per-name exception (`_file.is_open`). There was no regex over raw text.
- **Collision checks:**
  - No group 1 or group 3 name was renamed to an identifier already in the code, except `instanceId` and `resourcePath`. Those exist only as data members of other structs or as locals in unrelated classes; they are not reachable from the renamed accessors, and the build confirms it.
  - No new UPPER_SNAKE_CASE name is `#define`d in the Windows SDK, the MSVC headers or the fetched dependencies. A control search found `ERROR` and `DELETE`, which shows the search works.
- **Order:** group 1, then group 3. Group 2 (variables) was not started (12.5).

### 12.3 Review comment corrections

- **`VoicePlayer::run`:** the comment no longer promises the engine is always told; it names the unguarded calls (HC2).
- **The report catch:** it now says `report()` may already have logged a failed attempt.
- **`GameContext::claimVoicedPresentation`:** it now lists `endVoice`, a context change, `cancelTurn` and a newer `beginTurn`.

All three edits are comment-only, so the tokens match the group 3 snapshot.

### 12.4 Checks

- **Tokens:** `verify.py` compares the before and after token streams, ignoring comments and whitespace. Every string, character, number, punctuation mark and whole directive must match, and every differing identifier must be an approved old→new pair.
  - Group 1, group 3 and the final tree against the pre-batch snapshot: 14 / 14 files pass.
  - The comment fixes: identical tokens.
  - **Negative control:** a copy with four seeded changes failed on all four: a string literal, an unapproved rename, an added directive and a wrong new name.
  - Only six old names remain in code, all of them external: the four `RE::…::kContinue` uses and the two `_file.is_open` calls.
- **Builds:** the existing offline `b1-plugin-build`, after each group and after the comment fixes. Shadowing warnings C4456–C4459 were forced on in every build; the baseline rebuild before the batch had none.
  - A scratch file proved the forcing works: it raised C4458 and C4459.
  - Every build: 0 warnings and 0 errors. `chim.dll` is x64 (machine `0x8664`).
- **Probes:**
  - `chim_probe` with no arguments exits with 2, and its usage text is identical.
  - A 3-second run against a closed port stops cleanly. The log matches Batch 2 except the values expected to differ on each run: the random `game_instance_id`, the timestamps and the timing (`stop_ms=1999` against `1988`). *(Wording corrected in Batch 4; the original said only the timing differed.)*
  - The scratch SHA-256 probe needed only the `sha256Hex` symbol name changed. Its output is byte-identical to Batch 1, with 0 known-vector failures.
  - The catch probe passed unchanged: `worker_error=1 report_failed=1 ended_calls=1`.
- **Git:** `git status --short` is unchanged from before the batch.

### 12.5 Coding standards check and open items

- **Rules checked:** camelCase methods, UPPER_SNAKE_CASE constants, PascalCase types (already met), external names unchanged, and accurate comments next to renamed code.
- **Still open:**
  - **Group 2 (variables): not started.** That is 190 names: `a_` parameters, `_name` members and `g_name` globals. Of these, 133 would collide with an existing identifier or with each other if the prefix were simply dropped. Examples: `_log`, `a_log` and `g_log` would all become `log`; `_ended` would clash with the method `ended()`; `g_chatOpen` would clash with `chatOpen()`. These need hand-picked names and a shadowing check per class, so they belong in their own batch. A starting list is in `plugin-b3-g2-pending-proposal.txt`; it is not approved.
  - **Batch 1's camelCase identifiers** now sit alongside the remaining `a_`, `_` and `g_` names.
  - HC2, architecture and folders (3.7), and the items in 11.6 are unchanged.
- **Proof limits:**
  - A clean build and matching tokens show the renames are consistent. They do not exercise the game-thread paths.
  - Nothing ran in Skyrim, PrismaUI or SKSE.

## 13. Batch 4 — variable naming (2026-10-19)

- **Scope:** variable names only, in the 14 first-party files in `src/`. Nothing else changed: no behaviour, no refactoring, no moved files, and the Batch 3 function and constant names are untouched. `PrismaUI_API.h` is byte-identical (SHA-256 `2b449bc0…b37`). Nothing was committed, deployed or run in game.
- **Evidence:** `D:\build\chim4-standards-fixes-20261019\plugin-b4*`. It holds the snapshots before each group, the explicit mappings (`plugin-b4-g1/g2/g3-mapping.tsv`), rename and reverse logs, diffs, build logs, probes and the scripts in `plugin-b4-tools/`. No helper was added to the repository.
- **Independent review:** pending.

### 13.1 What was renamed

The prefix was not just dropped, because 133 of the 190 names would then collide (12.5). Each legacy prefix became a readable camelCase prefix instead:

| Group | Legacy form | New form | Names | Uses renamed | Example |
|---|---|---|---|---|---|
| 1. Globals | `g_name` | `globalName` | 27 | 271 | `g_log` → `globalLog`, `g_chatOpen` → `globalChatOpen` |
| 2. Members | `_name` | `memberName` | 53 | 582 | `_log` → `memberLog`, `_ended` → `memberEnded` |
| 3. Parameters | `a_name` | `argName` | 110 | 1,309 | `a_log` → `argLog`, `a_turnId` → `argTurnId` |

- Every `a_` name was a function or lambda parameter; none was a local variable.
- 61 comment lines that named a renamed variable were updated to match (5, 14 and 42 lines per group), for example "The caller holds memberMutex" and "Waits up to argWait".
- **Unchanged on purpose:** every string, character, number and directive, so JSON keys, log event names and wire fields are unchanged. External SDK, std, nlohmann and httplib names are also unchanged. None of the 190 names appears in a string, character or directive token.

### 13.2 Method and checks

- **Inventory:** a lexer pass listed every identifier token starting with `a_`, `g_` or `_`: exactly 190 names, all first-party.
- **Collisions:** none of the 190 new names already exists as a token in the 15 `src/` files or the two scratch probes, or inside any of their strings or comments, and no two old names share a new name. Old names were all distinct, so the relationship between any two names in a scope is unchanged.
- **Macros:** no new name is `#define`d in the Windows SDK 10.0.26100, MSVC 14.44.35207, CommonLibSSE-NG, cpp-httplib or nlohmann headers. The control names `DELETE` and `CPPHTTPLIB_VERSION` were found.
- **Per group:** snapshot, then the explicit mapping applied token by token, `verify.py`, the reverse check and a build.
  - `verify.py`: 14 / 14 files pass for every group and for the final tree against the pre-batch snapshot.
  - **Reverse check:** applying the inverse mapping to the result gives files byte-identical to the snapshot, comments included: 14 / 14 for each group and for the final tree.
  - **Negative control:** a copy with five seeded changes. `verify.py` failed on the string literal, the wrong new name and an unapproved code rename. The reverse check failed on all four changed files, including an unapproved rename in a comment and a comment-only edit that `verify.py` ignores by design.
  - Afterwards, no `a_`, `_` or `g_` identifier remains in first-party code.
- **Builds:** the existing offline `b1-plugin-build`, with shadowing warnings C4456–C4459 raised to level 1 (baseline 0). There was an incremental build after each group and a full rebuild at the end. Every build had 0 warnings and 0 errors.
- **Final artifacts:** both are PE32+ x86-64 and newer than every source file.
  - `chim.dll`: SHA-256 `9a726bf2…81e8e4`.
  - `chim_probe.exe`: `58f9fc9d…0a46c84`.
  - `chim_transport.lib`: `9526497b…f7cf40`.
  - All hashes are in `plugin-b4-artifacts-sha256.txt`.
- **Probes:** the probe sources needed no symbol changes.
  - `chim_probe` with no arguments exits with 2, and its usage text is identical.
  - A 3-second closed-port run exits with 0. Its log matches Batch 3 apart from the random `game_instance_id`, the timestamps and the timing (`stop_ms=2014` against `1999`).
  - The SHA-256 probe output is byte-identical to Batch 3, with 0 known-vector failures.
  - The catch probe passes: `worker_error=1 report_failed=1 ended_calls=1`.
- **Git:** `git status --short` is unchanged from before the batch.

### 13.3 Documentation follow-ups from the Batch 3 review

- `docs/implementation.md` (4 lines) and `docs/s7-voice.md` (11 lines) now use the Batch 3 identifiers. Only code spans were changed, for example `claimPresentation()`, `RequestHandler::handleTurnReply`, `CHAT_BLOCKING_MENUS` and `sha256Hex`. Wire strings and log event examples are unchanged. Neither document named a Batch 4 variable.
- The closed-port wording in 12.4 now also lists the random instance ID and the timestamps as expected differences.

### 13.4 Checklist

| # | Item | Status |
|---|---|---|
| 1 | Batch 3 independent review passed before starting | Done (`plugin-b3-review.json`) |
| 2 | Inventory and explicit mapping for each group | Done: 27 + 53 + 110 = 190 names |
| 3 | New names collision-free, and no macro clashes | Done |
| 4 | Snapshot, verify, reverse check and shadow build after each group | Done for groups 1–3 |
| 5 | SDK header, strings, directives, numbers and external names unchanged | Done |
| 6 | Comment references updated | Done (61 lines) |
| 7 | Final rebuild, probes and hashes | Done |
| 8 | Docs updated (13.3) | Done |
| 9 | Independent review of Batch 4 | **PASS** — plugin-final-review.json; independent token/binding checks and artifact hashes verified |

### 13.5 Coding standards check and open items

- **Rules checked:** camelCase variables (`coding_standards.txt:50`), external names unchanged, comments still accurate next to renamed code, and no change in formatting or behaviour. Some comment lines are now a few characters longer; the standard sets no line length.
- **Still open:** HC2, architecture and folders (3.7), and the items in 11.6. Sections 1–12 describe earlier names and line numbers.
- **Proof limits:**
  - Matching tokens, byte-identical reverse output and a warning-free build show that the renames are consistent and change no other token. They do not exercise the game-thread paths.
  - The shadowing warnings do not reliably catch a local that hides a member function. The new names avoid that case because none of them existed before.
  - Nothing ran in Skyrim, PrismaUI or SKSE.

### 13.6 Final independent review — 2026-10-19

- [x] Opus 5.5 final review passed with no blockers (`plugin-final-review.json`). Its separate lexer verified all 190 names and 2,162 uses, preserved strings/directives, and unchanged SDK header. It checked name binding independently of compilation and matched final source/artifact hashes.
- [x] Remaining old names in the original HC1 table are historical. Current equivalents are `chatVoiceEnded`, `onChatDomReady` and `endVoice`; HC1 recovery was addressed in batch 1, with event-driven and overflow limits recorded there.
- [x] Collision review noted an unrelated `RE::GASEnvironment`/`RE::GFxMovieRoot` member named `globalContext`. No changed class inherits those types and no relevant using-directive makes it visible; it does not collide with this plugin's global.
- [ ] HC2 exception-boundary robustness and architecture/folder consolidation remain follow-ups. This pass does not establish full compliance with every architectural recommendation.
- [ ] Game-thread recovery and PrismaUI behavior remain untested in game. No installation, deployment, commit or publication occurred.

Compiler evidence caveat: group builds explicitly record the shadow-warning flags. The final aggregate log does not echo the CL environment itself; independent binding analysis supplements that evidence. No claim of dynamic race or in-game verification is made.

## 14. Batch A — worker exception boundaries, HC2 (2026-10-19)

- **Scope:** HC2 only, in `transport.h`, `transport.cpp`, `requests.cpp`, `context.cpp`, `chat.cpp` and `voice.cpp`. No other file changed, nothing moved, and no worker's control flow, locking, cancellation or game-thread dispatch changed. `plugin.cpp` starts no threads and was not touched. Nothing was committed, deployed or run in game.
- **Evidence:** `D:\build\chim4-architecture-20261019\plugin-a\`: `hc2.diff` (against the `plugin-before` snapshot, which matched `src/` byte for byte before the edit), `build.log`, `hc2_probe.cpp`, `probe-build.log`, `probe-output.txt`, `artifacts-sha256.txt` and `status-after.txt`.

### 14.1 What changed

- **One no-throw logging helper.** `Log::writeFailure(event, prefix, value, error) noexcept` writes `<prefix><value> what=<message>`, or `what=non_standard_exception` for an exception not derived from `std::exception`. It builds the line itself, so a catch handler never allocates a string before calling it. If the line cannot be built or written, it is dropped on purpose: the log is the only place a worker can record its own failure. This is the same documented exception as `logEnqueueFailure` (Batch 1).
- **Thread entries.** All five `std::thread` lambdas (`NotificationClient`, `RequestHandler`, `ContextPublisher`, `ChatWorker`, `VoicePlayer`) now wrap `run()` in `try`/`catch (...)` and log `<area>_worker_aborted`. An exception that reaches the thread entry ends only that worker; it no longer calls `std::terminate` and ends the game. `stop()` still joins normally.
- **Per-item handlers.** `catch (const std::exception&)` became `catch (...)` with `writeFailure` in: the request worker loop, the notification receive loop and its `onNotification` call, the context publish attempt (still throttled; the count is formatted with `std::to_chars`, so the handler cannot allocate), `ChatWorker::notify`, the chat cancel, and the voice cache sweep.
- **Chat recovery.** The exception is captured with `std::current_exception()` and the recovery runs after the handler. The log line, cancel and `notify` cannot throw. As first written, building the result copied the turn ID before the slot was cleared, so an allocation failure there could leave the slot held and the owner without a result; Batch A2 (14.5) clears the slot first and moves the ID. The order of the other steps is unchanged.
- **Voice recovery.** The exception is captured the same way. There are three guards, not one per step: `cancel`, `finish` and `poll` share one (`voice_cleanup_error`), then `report` (`voice_delivery_report_failed`) and `ended` (`voice_ended_error`) each have their own. `poll` runs last in the shared guard, and `cancel`/`finish` can only throw if locking fails, so a throw there skips nothing that matters. The later guards and the active-slot release still run. The Batch 2 inner log guard is now inside `writeFailure`. As first written, a throw from `removeCache` or `ended()` at the end of a normal `process()` reached this recovery, which reported and called `ended()` again; Batch A2 (14.5) fixes that.
- **Log format.** Event names and fields are unchanged except: three new events (`<area>_worker_aborted`, `voice_cleanup_error`, `voice_ended_error`); `chat_notify_error` now carries `turn_id=`; and `context_publish_failed` from an exception now writes `failures=` before `what=`.

### 14.2 Validation

- **Build:** existing `b1-plugin-build`, Release, MSVC `/W4 /EHsc`: `CommonLibSSE.lib`, `chim_transport.lib`, `chim.dll` and `chim_probe.exe` built with exit 0 and no warnings or errors. SHA-256 prefixes: `chim.dll` `b0956950b24d`, `chim_probe.exe` `305371b13281`, `chim_transport.lib` `de5f020f6cba` (full values in `artifacts-sha256.txt`).
- **Failure-injection probe:** `hc2_probe.exe`, linked against the built `chim_transport.lib`, exit 0, `failures=0 PASS`, 26 checks. An `ftp://` API base makes cpp-httplib throw `std::invalid_argument`; a fake `VoiceEngine` and chat callback throw `std::runtime_error` or `int`.
  - `writeFailure`: a standard exception is described with control bytes escaped, `int` is written as `non_standard_exception`, a null pointer as `what=unknown`, and a write to a log that could not open returns without throwing.
  - Voice job 1: a standard exception from `process()`; then a standard exception from `poll()` in cleanup, a failing report and an `int` from `ended()`. All four lines were logged.
  - Voice job 2: an `int` from `poll()` inside `process()`; then an `int` in cleanup, a failing report and a standard exception from `ended()`. All four lines were logged.
  - Voice job 3 was still served, but it was not a clean job: its report threw inside `process()` (the `ftp://` base), so it also went through recovery (`voice_worker_error`, then a second report attempt). `ended()` ran exactly once per job (3), but no job reached a throw after a successful report, so this run did not cover that path. `voice_worker_aborted` never appeared and `stop()` joined (`voice_worker_stopped`).
  - Chat: two submissions failed in `process()`; the callback threw `int`, then `std::runtime_error`. Both were logged with their turn IDs, each submission produced exactly one `unreachable` result, the second submission was accepted after the first settled, and `stop()` joined.
  - Reaching the summary line shows no injected exception ended the process.
- **Git:** `git status --short` lists the same files as before the batch; nothing was staged or committed.

### 14.3 Limits

- The thread-entry guards were built but not exercised. Reaching them needs a throw from a lock, condition-variable wait or allocation outside the per-item `try`, which cannot be injected without a test hook in product code.
- `RequestHandler`, `NotificationClient` and `ContextPublisher` were not driven by the probe; their change is the same `catch (...)` plus `writeFailure` pattern verified above. The context handler was checked by review and build only.
- A real out-of-memory failure was not reproduced. In the per-item handlers, the logging cannot throw; an allocation failure elsewhere (for example copying a submission or job out of its slot) now reaches the thread-entry guard, which logs and ends that worker instead of the process.
- As first written, an aborted worker stopped silently: its thread stayed joinable, so `VoicePlayer::dispatch` and `ChatWorker::submit` kept accepting work that was never processed. Batch A2 (14.5) makes the abort handlers refuse new work.
- Older and unchanged by this batch: an exception inside the receive loop skipped `onConnection("")`, leaving the old client ID set until the next welcome. Batch A2 (14.5) fixes it.
- With MSVC `/EHsc`, `catch (...)` catches C++ exceptions only. Structured exceptions such as access violations are unchanged and still end the process.
- The probe was not run against the `plugin-before` sources, so there is no recorded crash for the old code; the old handlers caught `std::exception` only, which made an `int` throw fatal by the language rules.
- The Batch 2 to 4 catch probe was not rerun.
- **Remaining matches outside the worker boundaries, left unchanged:** `requests.cpp:694, 820, 1053` and `transport.cpp:192` still catch `std::exception` only. They run inside a worker item or in `start()`, so a non-standard exception there now reaches the per-item `catch (...)` or the caller, not `std::terminate`.
- Nothing ran in Skyrim, PrismaUI or SKSE.

### 14.4 Coding standards check

- **Rules checked:** explicit error handling with no silent failure (every new handler logs, and the one deliberate drop is documented); thread safety (no new shared state, no lock held across the new calls, and no change to which thread calls the engine); a comment on the new method and on each changed handler; camelCase names; four-space indentation and same-line braces in the changed lines; each file's existing line endings kept (CRLF in `requests.cpp`, `context.cpp`, `chat.cpp` and `voice.cpp`, LF in `transport.h` and `transport.cpp`).
- **Justified exceptions:** `writeFailure` drops a line it cannot write, as explained above. The thread-entry lambda is repeated in five `start()` methods rather than extracted, because each is six lines and needs its own event name (Avoid Over-Fragmentation).
- **Independent review:** PASS with five non-blocking findings (`plugin-a-review.json`); they are addressed in 14.5.

### 14.5 Batch A2 — corrections from the HC2 review (2026-10-19)

- **Scope:** the five findings of the independent HC2 review, in `voice.cpp`, `voice.h`, `chat.cpp`, `requests.cpp` and `transport.cpp`, plus 14.1 to 14.3 above. Nothing moved, no new type or helper, and no change to which thread calls the engine. Nothing was committed, deployed or run in game.
- **Evidence:** `D:\build\chim4-architecture-20261019\plugin-a2\`: `a2.diff` (103 changed lines against the `before` snapshot taken just before the edit), `build.cmd`/`build.log`, `hc2_probe.cpp`, `build-probe.cmd`, `probe-build.log`, `probe-output.txt`, `baseline\` (the same probe built against `before`), `artifacts-sha256.txt`, `status-before.txt` and `status-after.txt`.

**What changed**

1. **Grouped cleanup documented.** The `VoicePlayer::run` comment now says that `cancel`, `finish` and `poll` share one guard, and 14.1 is corrected. The grouping itself is unchanged.
2. **No second report or `ended()` after a later failure.** `process()` now stops once the voice has settled and is logged. `run()` then does the tail once for every voice: report, cache removal (only when `process()` returned normally, as before), then `ended()`, each with its own guard. A throw from the report, `removeCache` or `ended()` is logged once and no longer goes through recovery, so the report is not repeated and `ended()` is not called twice. Recovery for a throw inside `process()` is unchanged: cleanup, one report, one `ended()`. A throwing `removeCache` now logs `voice_cache_error` with `speech_id=`.
3. **Chat recovery avoids allocation in Release.** The slot is cleared first, then `result.turnId = std::move(submission.turnId)`. `"unreachable"` fits MSVC's short-string buffer, so in the Release build the result normally needs no allocation and the owner gets its one `unreachable` result. Recovery is best effort: in Debug, MSVC iterator debugging makes `std::string` constructors allocate, and a real out-of-memory failure or a failing mutex (`system_error`) can still stop the owner from being told. Copying the submission out of the slot, before `process()`, can still fail; that reaches the thread-entry guard with the slot held, and the abort change below then refuses further submissions.
4. **Aborted workers refuse new work.** The thread-entry handlers of `VoicePlayer`, `ChatWorker` and `RequestHandler` set `memberStopping` (an atomic store, which cannot throw) before logging `<area>_worker_aborted`. `dispatch()` then settles each new voice at once as `not_spoken` and reports it on the calling thread, `submit()` returns false, and `RequestHandler::enqueue()` drops the item with the new `work_rejected reason=worker_stopped` line (also logged for an item that arrives during `stop()`, which was already dropped silently). `NotificationClient` and `ContextPublisher` take no work. A voice queued or active when the worker aborts was still not reported; settling those needed the abort handler to drain the queue, which was left out to keep the change small. Batch R (section 16) adds that drain.
5. **Transport identity cleared on exception.** `connectionClientId` now lives outside the `try` in `NotificationClient::run`. The normal path clears it after `onConnection("")`; if the connection ended with an exception after a welcome, `onConnection("")` runs after the handler, in its own guard, so the request handler normally drops a dead connection's client ID. If both `onConnection("")` calls throw, the stale ID remains, but each failure is logged.

**Validation**

- **Build:** existing `b1-plugin-build`, Release, MSVC `/W4 /EHsc`: `chat.cpp`, `requests.cpp`, `transport.cpp` and `voice.cpp` recompiled; `chim_transport.lib`, `chim.dll` and `chim_probe.exe` linked with exit 0 and no warnings or errors. SHA-256 prefixes: `chim.dll` `7050412eca39`, `chim_probe.exe` `4d223aef80be`, `chim_transport.lib` `e121103f0345`.
- **Probe:** `hc2_probe.exe` linked against the rebuilt `chim_transport.lib`, exit 0, `failures=0 PASS`, 52 checks. Its only compiler warning is C4127 inside the scratch build's own copy of `httplib.h`.
  - All HC2 checks still pass. Voice job 3 now settles normally and its throwing report is logged once as `voice_delivery_report_failed`, with no `voice_worker_error`; jobs 1 and 2 each have exactly one report attempt.
  - New: a local cpp-httplib server on `127.0.0.1` acknowledges the delivery route. Job 4 is reported successfully and `ended()` throws `std::runtime_error`; job 5 the same with `int`; job 6 is later work with no throws. Each job had exactly one delivery POST and one `voice_delivery_posted` line, the acknowledgement matched, there was no recovery, each `ended()` failure was logged once, `ended()` ran three times in total, job 6 ended cleanly and `stop()` joined.
  - Chat: each submission still produced exactly one `unreachable` result carrying its own turn ID (`turn_chat_1`, `turn_chat_2`) after the move, and both callback failures were logged.
- **Baseline:** the same probe built from the `before` sources failed 9 checks (exit 1). Jobs 4 and 5 were each posted twice, `ended()` ran 5 times for 3 jobs, and job 3 went through recovery. One failure, `log: closed log setup`, is only because the baseline ran from a folder without `hc2_probe.cpp`, not a code difference.
- **Git:** `git status --short` is identical before and after; nothing was staged or committed.

**Limits**

- The abort path (finding 4) and the transport exception path (finding 5) were checked by review and build only. Reaching them needs a throw outside the per-item guards or from the WebSocket client, which cannot be injected without a test hook. The probe's "submit refused once stopped" check covers a normal stop, not an abort.
- After an abort, `dispatch()` settles new voices with reason `shutdown`, because it reads the same stop flag; the server sees `not_spoken` either way.
- The line numbers in the 14.3 list of remaining `std::exception` catches are from before A2; they are now `requests.cpp:703, 829, 1062` and `transport.cpp:192`.
- Nothing ran in Skyrim, PrismaUI or SKSE.

**Coding standards check**

- **Rules checked:** a purpose comment on each changed method and handler (the `run()`, `process()`, `enqueue()` and thread-entry comments were updated to match the behaviour); explicit error handling, with each new guard logging once; thread safety (the abort handlers store an existing atomic, and `enqueue()` logs after releasing its mutex); camelCase names; four-space indentation and same-line braces; existing line endings kept (CRLF in `voice.cpp`, `chat.cpp` and `requests.cpp`, LF in `voice.h` and `transport.cpp`); no nested ternaries added.
- **Remaining deviations:** none introduced. The items under Limits above are open gaps, not exemptions.

## 15. Batch B — plugin infrastructure extraction, part of 3.7 (2026-10-19)

Two pieces of shared infrastructure moved out of `plugin.cpp` into classes. Chat, voice, capture and presentation code was not rearranged, and the portable `chat`, `voice`, `transport`, `requests`, `context` and `json_http` files and `PrismaUI_API.h` are byte-identical to before.

### 15.1 What changed

- **`src/core/PluginConfig.h/.cpp` (new):** `chim::PluginConfig::load(path, log)` replaces `readConfig`. The parser, accepted keys, defaults and log lines are unchanged; it takes the INI path as a parameter (the plugin passes `DEFAULT_INI_PATH`) and has no SKSE dependency.
- **`src/skyrim/GameTaskDispatcher.h` (new, header-only template):** `chim::GameTaskDispatcher` replaces `runGameTask`, `TaskSlot`, `TaskStatus` (now `chim::GameTaskStatus`) and `globalTaskQueued`. Queueing goes through an injected scheduler; `plugin.cpp` supplies `scheduleSkseTask` (the SKSE task interface adapter) and `logEnqueueFailure`, so the header has no CommonLibSSE dependency. Single-flight compare-and-swap, abandon-before-start, the 1 s grace period for started tasks and "the game thread never waits" are preserved.
- **Fixes:**
  - The slot is now allocated before the queued flag is taken. Before, a `make_shared` throw after the compare-and-swap escaped `runGameTask` and left the flag set, so every later capture and presentation returned busy until restart. An allocation failure is now reported (`game_task_enqueue_failed task=game_task`) and returns `SCHEDULE_FAILED`.
  - The game-thread callback releases the flag through an RAII guard on every path. The result hand-off into the slot is guarded: if it throws, the worker receives `THREW` instead of the exception escaping into the game's task loop. Nothing leaves the callback.
- **`plugin.cpp`:** the entry point creates the dispatcher (process lifetime, never destroyed, like the other plugin objects) and loads `PluginConfig`; the three callers use `globalGameTasks->run`. `<fstream>` and `<condition_variable>` are no longer included. 2,100 → 1,953 lines. `CMakeLists.txt` adds the three files to the `chim` target.

### 15.2 Validation

- **Build:** existing `b1-plugin-build` (Release) exited 0 with no warnings or errors; `PluginConfig.cpp` and `plugin.cpp` were compiled into `chim.dll`.
- **Scratch probe** (`D:\build\chim4-architecture-20261019\plugin-b\probe`, `/W4`, no warnings): 26/26 checks pass, five repeated runs identical.
  - INI parity, 11 cases (missing file, empty, CRLF, shipped `chim.ini`, case and spacing, invalid key codes, good-then-bad key, other sections and empty values, last value wins, `=` inside a value): values and log lines match a copy of the pre-batch `readConfig`.
  - Dispatcher through a fake game-thread queue: done; not-run keeps the flag until the abandoned task drains, without running its body; busy while queued; started task finishing in grace; started task exceeding grace → `UNKNOWN`, flag released when the body ends; body throw (standard and non-standard) → `THREW`; result hand-off throw → `THREW`; scheduler throw → `SCHEDULE_FAILED` and one report; no queue → `SCHEDULE_FAILED`, no report; recovery afterwards; an abandoned task returns at once on the game thread; 8 concurrent workers → exactly 1 done and 7 busy.

### 15.3 Limits and remaining 3.7 gaps

- The old allocation bug was confirmed by reading the code, not reproduced; the probe cannot make `make_shared` fail. The SKSE adapter itself ran only in the build, not in Skyrim.
- `plugin.cpp` remains a monolith for feature work: load and menu tracking, location and dialogue capture, reply presentation, the whole PrismaUI chat panel, voiced playback, deferred-work retries and about 25 namespace-scope globals are still free functions and globals in one file. The entry point still wires everything directly.
- `PluginConfig` keeps a private `lower()`; `plugin.cpp` keeps its own `lower()` for plugin names. This is a two-line duplicate kept to avoid a shared utility file for one function.
- The other direct `AddTask` sites (chat render, context check, command, DOM ready, voice start/poll/end) do not use the dispatcher, because they are fire-and-forget rather than bounded waits.

### 15.4 Coding standards check

- **Rules checked:** purpose comment on each new file; a comment on every new method, two or more on the complex ones (`load`, `run`, `makeTask`, `waitForResult`); PascalCase types, camelCase methods and variables, UPPER_SNAKE_CASE constants, `member` prefix for private class fields (plain-data `Slot` and the public `PluginConfig` settings keep unprefixed names, as the old `TaskSlot` and `Config` did) and `arg` prefix for parameters; four-space indentation and same-line braces; RAII for the flag release; shared ownership for state a late task can touch; no nested ternaries; `plugin.cpp` CRLF line endings kept.
- **Remaining deviations:** the gaps in 15.3. Nothing ran in Skyrim, PrismaUI or SKSE.

### 15.5 Independent reviews and comment corrections (2026-10-19)

- **Batch A2 review:** PASS, no blockers (`plugin-a2-review.json`). Non-blocking notes: 14.5 items 3 and 5 and the `ChatWorker::run` comment stated absolute guarantees. Not verified by that reviewer: the abort and transport exception paths (code reading only), no rebuild, nothing in Skyrim.
- **Batch B review:** PASS, no blockers (`plugin-b-review.json`). It confirmed evidence hashes, protected-file hashes, the build and the 26/26 probe. Non-blocking notes: the dispatcher reporter comment omitted slot allocation failure, the scheduler catch comment said the caller reports, the `taskEnqueueFailures`/`logEnqueueFailure` comments mentioned only `AddTask`, the entry-point lifetime list omitted the dispatcher, and the deleted `QueuedRelease` copy members had no comment. Not verified by that reviewer: `scheduleSkseTask` at runtime, allocation and slot-lock failure paths, nothing in Skyrim.
- **Corrections:** comments only, in `chat.cpp`, `plugin.cpp` and `GameTaskDispatcher.h`, plus 14.5 items 3 and 5 above. Recovery is now described as best effort under memory or mutex failure. No executable code changed; evidence in `D:\build\chim4-architecture-20261019\plugin-comments\` (`before\` snapshot, `comments.diff`, comment-stripped token comparison). No rebuild was needed for a comments-only change, and none was run.

## 16. Batch R — recovery of queued and active work after a worker abort (2026-10-19)

- **Scope:** abort recovery only, in `voice.h`, `voice.cpp`, `chat.h`, `chat.cpp`, `requests.h` and `requests.cpp`. Feature separation is not part of this batch. No file moved, no new type, and no change to the normal `stop()` path, the protocol or its reason allowlists, or which thread calls the engine. Nothing was committed, deployed or run in game.
- **Evidence:** `D:\build\chim4-recovery-separation-20261019\recovery\`: `recovery.diff` (150 changed lines against `..\plugin-before`, which matched `src\` byte for byte before the edit), `build.cmd`/`build.log`, `recovery_probe.cpp`, `force_open.h`, `build-probe.cmd`/`probe-build.log`, `probe-output.txt`, `probe-logs\`, `artifacts-sha256.txt` and `status-after.txt`.

### 16.1 What changed

Before this batch, the thread-entry handlers of `VoicePlayer`, `ChatWorker` and `RequestHandler` set `memberStopping` and logged `<area>_worker_aborted`, but work already accepted stayed in the queue or slot and was never settled (14.5, item 4). Each of the three classes now has one private method, `abandonAfterAbort() noexcept`, which its thread-entry handler calls after the existing log line. Each one:

1. **Closes acceptance and takes ownership in one step.** Under the worker's existing mutex it sets the stop flag and swaps the queue (for voice, also moves the active slot; for chat, swaps the held submission) into locals. `dispatch()`, `submit()` and `enqueue()` already check the flag under the same mutex, so a racing call either completed before the swap (and its work is settled here) or sees the flag and handles its own work as before. No item is owned twice. If the mutex itself throws, the flag is still stored, the failure is logged (`voice_recovery_error`, `chat_recovery_error`, `request_recovery_error`) and the work stays stranded; that is reported, not hidden.
2. **`VoicePlayer`:** each taken voice is cancelled and settled as `not_spoken` with `playback_failed` (already allowlisted), reported once with the existing `SHUTDOWN_BUDGET`, and `ended()` is called once; each step has its own guard, as in `run()`. Only the active voice gets one `poll()`, so the game thread stops a handle that is still playing. Nothing is downloaded or started again. A new worker-only flag, `memberActiveEnded`, is set once `run()` finished the active voice's tail, so an abort at the slot release does not report or end that voice twice. The active voice's cache file is left for the next start's sweep, because the game may still hold it. The line `voice_worker_recovered settled=<n>` closes the recovery.
3. **`ChatWorker`:** the held submission is settled as `unreachable`, the same outcome as a failed `process()`, through the existing `notify()`, which already logs callback failures. No HTTP runs: the loop can only end this way outside `process()`, either before the submission was posted or in `run()`'s recovery after its bounded cancellation was already attempted, so a turn the server still holds ends with the server's turn TTL. Logged as `chat_worker_recovered turn_id=<id> outcome=unreachable`.
4. **`RequestHandler`:** each queued item is dropped with `work_rejected id=<id> reason=worker_aborted`; nothing is fetched, captured, presented or posted. **Reason:** a queued item is only a notification ID. Its stored request, reply text, speech metadata and (for requests and captures) fences have not been fetched, and the result, snapshot and presentation reports all need them, so the protocol has no safe report to send without fetching. Fetching or presenting during an abort would act on effects the worker never checked. The server expires the request or turn at its own deadline. The loop can only end this way between items, so no item is half processed.

The thread-entry comments, the new method comments and 14.5 item 4 were updated to match.

### 16.2 Validation

- **Build:** existing `b1-plugin-build`, Release, MSVC `/W4 /EHsc`: `chat.cpp`, `requests.cpp`, `transport.cpp` and `voice.cpp` recompiled; `chim_transport.lib`, `chim.dll` and `chim_probe.exe` linked with exit 0 and no compiler warnings or errors. SHA-256 prefixes: `chim.dll` `a0b47d153bb7`, `chim_probe.exe` `c559225c9424`, `chim_transport.lib` `1a4efdbef9d9`.
- **Scratch probe:** `recovery_probe.exe`, exit 0, `failures=0 PASS`, 38 checks. It is compiled with the product `voice.cpp`, `chat.cpp` and `requests.cpp` plus a scratch-only force-included header that opens private members after the library headers; no product test hook was added. A local cpp-httplib server on `127.0.0.1` counts delivery POSTs and any other request. The only compiler warnings are C4127 inside the scratch build's copy of `httplib.h`.
  - **Chat, real abort:** a replaced `operator new` fails the submission copy inside `ChatWorker::run()` on the worker thread, so `std::bad_alloc` reaches the real thread-entry handler. The held submission produced exactly one `unreachable` result; the callback threw `int` on it and `chat_notify_error` was logged once. Four racing threads made 800 `submit()` calls and none was accepted (the slot was held, then closed); a later `submit()` returned false. `stop()` joined promptly.
  - **Voice, active + queued + racing:** with a joinable stand-in worker, one active and two queued voices, `abandonAfterAbort()` ran while another thread dispatched six more voices. All ten voices (the six racing ones and one dispatched after recovery included) had exactly one delivery POST and exactly one `ended()`. The active and queued voices were settled as `playback_failed`, `start()` was never called, `poll()` ran once, a throwing `ended()` was logged once, a second recovery settled nothing, and there was no other HTTP. Recovery took milliseconds and `stop()` joined promptly.
  - **Voice, failing reports and an already-ended active voice:** with a closed port, two queued voices were each reported once and logged `voice_delivery_unacknowledged`; recovery took about 4.0 s for both. An active voice marked as already ended was neither reported nor ended again.
  - **Requests:** three queued items and ten racing `enqueue()` calls; each of the 14 items appeared exactly once, as `worker_aborted` (3) or `worker_stopped` (11). There was no HTTP and no location or dialogue call.
- **Git:** `git status --short` lists the same 26 entries as before the batch; nothing was staged or committed.

### 16.3 Limits

- Only the chat abort was injected through the real thread entry. `VoicePlayer::run()` and `RequestHandler::run()` have no unguarded allocation or callback outside the per-item guards, so their recovery method was called directly, with the private slots set up as an abort would leave them. The voice and request thread-entry lambdas that call it were checked by review and build only.
- A failing worker mutex was not reproduced; the `*_recovery_error` paths were checked by review only.
- **Join bound:** voice recovery makes at most `MAX_QUEUED_VOICES + 1` (3) reports, each bounded by `SHUTDOWN_BUDGET` (1.5 s) plus the final attempt's connect time; the probe measured about 2 s per report against a refused local port. Chat and request recovery make no HTTP.
- After an abort, the server learns nothing about dropped request items or a chat turn whose cancellation already failed; it relies on its own expiry. A cache file left by an aborted active voice is removed by the next start's sweep, not at once.
- The probe was not run against the `plugin-before` sources, because the method it calls does not exist there; the earlier gap is the one recorded in 14.5.
- No automatic worker restart was added. Nothing ran in Skyrim, PrismaUI or SKSE.

### 16.4 Coding standards check

- **Rules checked:** a comment on each new method in the header and the source (the source comments are longer, as the methods are complex) and on the updated thread entries; explicit error handling, with every guard logging and the two lines that may be dropped documented in place; thread safety (the drain uses each class's existing mutex, no lock is held during HTTP or engine calls, the new flag is worker-only, and engine calls stay on the existing scheduling interface); camelCase names and the `member` prefix; four-space indentation and same-line braces; no nested ternaries; existing line endings kept (CRLF in `voice.cpp`, `chat.cpp`, `chat.h`, `requests.cpp` and `requests.h`, LF in `voice.h`).
- **Justified exceptions:** the three methods are similar but not shared, because each drains a different slot under a different mutex and settles its work differently (Avoid Over-Fragmentation). The probe's private-access header lives in the build folder only and is not product code.
- **Remaining deviations:** none introduced. The items under 16.3 are open gaps, not exemptions.

## 17. Separation 1 — plugin helpers, game state and SKSE tasks, B1 and B2 of 3.7 (2026-10-19)

- **Scope:** batches B1 and B2 of `separation-plan.json`. Stateless display and targeting helpers, load and menu state with the blocking-menu policy, and SKSE task scheduling with its failure counter moved out of `plugin.cpp` into classes. Capture, presentation, chat, voice, event sinks and deferred recovery stay in `plugin.cpp` and call the new owners. The portable `chat`, `voice`, `requests`, `context`, `transport` and `json_http` files, `PrismaUI_API.h` and `Data/PrismaUI` were not edited. Nothing was committed, deployed or run in game.
- **Evidence:** `D:\build\chim4-recovery-separation-20261019\separation-1\`: `before\` snapshot and `before-sha256.txt`, `tools\transform.py` (41 counted exact replacements), `plugin-mapping.txt` (every removed and replaced token), `separation-1.diff`, `build.cmd`/`build.log`, `exports-before.txt`/`exports-after.txt`, `strings-check.txt`, `artifacts-sha256.txt`, `probe\`, `status-before.txt`/`status-after.txt` and `concurrent-recovery-files-sha256.txt`.

### 17.1 What changed

- **`src/core/DisplayText.h/.cpp` (new):** `chim::DisplayText::copy` (was `displayText`) and `asciiLower` (was `lower`). The bodies are unchanged.
- **`src/skyrim/ActorTargeting.h/.cpp` (new):** `formName`, `textOrNull`, `referenceProvenance`, `targetReach` and `MAX_TARGET_DISTANCE`, as static members. The bodies are unchanged.
- **`src/skyrim/GameState.h/.cpp` (new):** owns the load generation, the loaded, Main Menu and loading-screen atomics and the last cell (game thread only). `beginLoad()` keeps "clear the flag, then increment", `beginNewGame()` keeps "increment, then set the flag" and `loadContext()` keeps "generation before flag". `enterCell()` replaces the compare-and-assign in `PlayerCellSink`. `menusBlock()`, `blockingMenuOpen()` (was `chatBlockingMenuOpen`) and `isBlockingMenu()` (was the two `std::ranges::find` checks in chat and voice) share the unchanged 25-entry `CHAT_BLOCKING_MENUS`.
- **`src/skyrim/SkseTasks.h/.cpp` (new):** `schedule()` (was `scheduleSkseTask`), `reportEnqueueFailure()` (was `logEnqueueFailure`; same 16-then-every-1024th limit and the same log line) and `TASK_GRACE`. The counter is an instance member. The dispatcher's `FailureReporter` is a plain function pointer with no user data, so the static trampoline reaches the single instance through a private pointer set once at plugin load. There is no exported mutable global and no service bag.
- **Not combined:** the three provenance re-checks (`presentDialogue`, chat send through `chatTargetFailure`, and the voice fence) differ in their preceding checks and in which provenance they compare against, so each call site keeps its own expression. Only the helper names changed.
- **`plugin.cpp`:** the entry point creates `SkseTasks` and `GameState` just before the dispatcher; both live for the process, like the other plugin objects, and the lifetime comment lists them. `globalGameState` is a file-local pointer, like `globalGameTasks`. Lines went from 1,955 to 1,779 and `RE::` uses from 62 to 55. CRLF line endings are kept. `CMakeLists.txt` adds the eight files to the `chim` target only.

### 17.2 Validation

- **Build:** the existing `b1-plugin-build` (Release) exited 0 with no compiler or linker warnings. All four new `.cpp` files and `plugin.cpp` were compiled, and `chim.dll` and `chim_probe.exe` were linked.
- **Exports:** `SKSEPlugin_Load`, `SKSEPlugin_Query` and `SKSEPlugin_Version`, the same names as the baseline.
- **Strings:** comparing the string literals in the old `plugin.cpp` with the new `plugin.cpp` plus the eight new files, the only differences are the new `#include` paths and the indentation between the menu-list entries. Log event names and reason codes are identical.
- **Task safety:** `plugin.cpp` went from 8 `AddTask` sites and 8 `catch (...)` blocks to 7 and 7. The moved pair (the scheduler's `AddTask`, which the dispatcher guards, and the reporter's log catch) is now in `SkseTasks.cpp`. No new header contains `extern` or a global.
- **Probe** (`probe\`, `/W4` with no warnings, three identical runs, 17/17 checks): it builds the live `DisplayText.cpp`, `GameState.cpp` and `SkseTasks.cpp` against a stub RE/SKSE header.
  - `copy` and `asciiLower` match verbatim copies of the old functions over 23,484 cases (UTF-8, control bytes, brackets, limits 3–40 and 128).
  - The load, new-game and readiness ordering, `enterCell`, the blocking-menu list, `menusBlock` and the missing-UI cases all match the old behaviour.
  - `schedule` covers the no-interface case, a queued task and a propagated `AddTask` throw. The report writes exactly 18 lines over 2,048 failures and nothing before the instance exists.
- **Not verified:** `ActorTargeting` (it needs live game objects) and the SKSE adapters at runtime. Nothing ran in Skyrim, PrismaUI or SKSE.

### 17.3 Concurrent changes and limits

- The independent recovery work changed `chat.cpp`, `requests.cpp` and `voice.cpp` at 14:07, after this batch's snapshot. This batch did not edit them. The rebuilt `chim.dll` (linked 14:09) therefore contains those changes too. Their hashes are recorded.
- 3.7 remains open: capture, presentation, chat, voice, event sinks and deferred recovery are still in `plugin.cpp` (B3–B6).

### 17.4 Coding standards check

- **Rules checked:** every new file has a purpose comment and every method has a comment; PascalCase types, camelCase methods, UPPER_SNAKE_CASE constants, `member` and `arg` prefixes; four-space indentation and same-line braces; no nested ternaries; the copy constructor and copy assignment are deleted on the counter owner; game-thread affinity is documented on each method.
- **Remaining deviations:** the private static instance pointer in `SkseTasks`, which the fixed function-pointer signature requires; the file-local `globalGameState` pointer, which remains until B6; and the open 3.7 gaps above.

## 18. Separation 2 — capture and presentation, B3 of 3.7 (2026-10-19)

- **Scope:** batch B3 of `separation-plan.json`. The location and dialogue sources, together with the location read, dialogue capture, presentation and fence helpers, moved out of `plugin.cpp` into `src/skyrim/GameCapture.h/.cpp`. A narrow `ChatTurnPresenter` interface replaces their two direct calls into the chat section. No chat, voice or event behaviour changed. The portable `requests`, `chat`, `voice`, `context`, `transport` and `json_http` files, `PrismaUI_API.h`, `GameTaskDispatcher.h` and `Data/PrismaUI` were not edited. Nothing was committed, deployed or run in game.
- **Evidence:** `D:\build\chim4-recovery-separation-20261019\separation-2\` contains:
  - `before\` snapshot and `before-sha256.txt`, `status-before.txt` and `status-after.txt`
  - `separation-2.diff`, `tools\compare.py` and `strings-check.txt`
  - `build.cmd` and `build.log`, `exports.cmd` and `exports-after.txt`
  - `baseline-artifacts-sha256.txt` and `artifacts-sha256.txt`
  - `probe\`

### 18.1 What changed

- **`src/skyrim/ChatTurnPresenter.h` (new):** an abstract class with `ownsTurn(turnId, rid)` and `present(fences, rid, speaker, text, voiced)`. Both are called on the game thread only.
- **`src/skyrim/GameCapture.h/.cpp` (new):**
  - `chim::GameLocationSource(GameState&, GameTaskDispatcher&)` and `chim::GameDialogueSource(GameState&, GameContext&, GameTaskDispatcher&, ChatTurnPresenter&)` implement the unchanged `LocationSource` and `DialogueSource` interfaces.
  - `readPlayerLocation`, `turnFenceFailure`, `presentFenceFailure`, `captureDialogue`, `presentDialogue` and `present` are private members.
  - `failure<Outcome>`, `MAX_CONSOLE_BYTES` (900) and `MAX_NOTIFICATION_BYTES` (150) are file-local.
  - Copying is deleted on both sources. `Log` is not needed: none of the moved code writes to the log.
- **Task lambdas:** these now capture `this` as well as the same by-value copies. Both sources are process-lifetime objects, so an abandoned task that runs later still finds them.
- **`plugin.cpp`:**
  - A temporary file-local `ChatPanelPresenter` adapter forwards `ownsTurn` to `chatOwnsTurn` and `present` to `presentChat`. B5 is planned to remove it.
  - The `globalGameTasks` pointer became a local `static` in `SKSEPluginLoad`, because nothing else used it.
  - The sources are now built from `*globalGameState`, `*context`, `*gameTasks` and the adapter, and the lifetime comment lists the presenter.
  - Lines went from 1,779 to 1,465. `RE::` uses went from 70 to 59; the other 11 moved to `GameCapture.cpp`, so the total is unchanged.
  - CRLF line endings are kept.
- **`CMakeLists.txt`:** adds only the three new files to the `chim` target.

### 18.2 Validation

- **Build:** the existing `b1-plugin-build` (Release) exited 0 with no compiler or linker warnings. `plugin.cpp` and `GameCapture.cpp` were compiled and `chim.dll` was relinked.
  - The new `chim.dll` hash is `86054881…`. The baseline was `10ce507c…`.
  - `chim_probe.exe` was not relinked, and its hash is unchanged (`e962a025…`).
- **Exports:** `SKSEPlugin_Load`, `SKSEPlugin_Query` and `SKSEPlugin_Version`, the same as before.
- **Moved code:** `tools\compare.py` normalizes the renames (`chim::` removed, `global*->` mapped to `member*.`, `chatOwnsTurn` and `presentChat` mapped to the presenter calls, `this` added to captures).
  - After that, all 11 moved function bodies are token-identical to the originals, 2,107 tokens in total. Every check, its order, every result code and message, the provenance comparison and the claim switch are unchanged.
  - The string-literal multiset (code only) lost nothing. It gained only `#include` paths.
- **Task safety:** across `plugin.cpp` plus `GameCapture.cpp`, there are 7 `AddTask` sites and 7 `catch (...)` blocks, the same as before. Dispatcher `run` calls are 3 before and 3 after.
- **Globals:** the new files have no `extern`, no `global` names and no tabs.
- **Untouched files:** every file outside `CMakeLists.txt`, `plugin.cpp` and the three new files matches its snapshot hash, including `Data/PrismaUI`. No concurrent edits happened during the batch, and `git status --short` is unchanged.
- **Seam probe** (`probe\`): `/W4` with no warnings, three identical runs, 37/37 checks.
  - **Build:** it compiles the live `GameCapture.cpp`, `GameState.cpp` and `DisplayText.cpp` and links the real `GameContext`, `isChatTurn` and `validVoiceType` from `chim_transport.lib`. It uses stand-in RE objects, stand-in `ActorTargeting` and a fake `ChatTurnPresenter`.
  - **Location:** covers the generation and not-loaded refusals before scheduling, a full capture, the menu and no-player cases, a schedule failure, and `CAPTURE_TIMEOUT`.
  - **Dialogue capture:** a stale context is refused before scheduling. A non-chat turn never asks the chat panel. An unowned chat turn is refused through the seam with the exact turn ID and rid. The fences are checked before chat ownership. Superseded, dynamic, missing, non-reference, player, dead, out-of-reach and provenance codes, and every snapshot field, are covered.
  - **Presentation:** covers `EXPIRED` and `TARGET_CHANGED`. Plugin names compare case-insensitively. A chat turn goes only to the seam, with the voiced flag, and never to the console or HUD. A throw becomes `unknown`. An NPC turn is shown once, and a second claim gets `CANCELLED`. A voiced claim keeps the voice turn. Superseded, cancelled, schedule-failure and `PRESENT_TIMEOUT` cases are covered. An abandoned task shows nothing when it runs later and frees the dispatcher.
- **Not verified:**
  - The two-line adapter forwards were checked by reading only.
  - The real `ActorTargeting` and the RE calls were not exercised.
  - Nothing ran in Skyrim, SKSE or PrismaUI.
  - The `chim.dll` still contains the earlier recovery-worker changes (see 17.3).

### 18.3 Coding standards check

- **Rules checked:**
  - Every new file has a purpose comment and every method has a comment.
  - PascalCase types, camelCase methods, UPPER_SNAKE_CASE constants, and the `member` and `arg` prefixes.
  - Four-space indentation, same-line braces and CRLF endings, like the other `skyrim/` files.
  - No nested ternaries. The one moved claim ternary is single-level and unchanged.
  - Copying is deleted on both sources. Game-thread or worker affinity is documented on each method.
  - No lock is held across engine or chat calls (unchanged).
- **Remaining deviations:**
  - The temporary `ChatPanelPresenter` adapter and the file-local `globalGameState` pointer stay in `plugin.cpp` until B5 and B6.
  - `<cmath>` is still included in `plugin.cpp` although its last use moved. It was left in to avoid unrelated churn.
  - The open 3.7 gaps: voice, chat panel, event sinks and deferred recovery (B4–B6).

## 19. Separation 3 — game voice, B4 of 3.7 (2026-10-19)

Started after the B3 review returned PASS. Evidence is in `D:\build\chim4-recovery-separation-20261019\separation-3\` (`before\` snapshot, `separation-3.diff`, `strings-check.txt`, `build.log`, `probe\`). Nothing was committed, deployed or run in Skyrim, SKSE or PrismaUI.

### 19.1 Changes

- **`src/features/voice/VoiceTurnOwner.h` (new):** the narrow chat seam for voice: `ownsVoice(turnId, rid)`, `voiceStarted(turnId)` and `voiceEnded(turnId, spoken, reason)`, all game-thread only.
- **`src/features/voice/GameVoice.h/.cpp` (new):** `chim::GameVoice(GameState&, GameContext&, Log&, void (*runDeferred)())`, a process-lifetime object with copying deleted.
  - It owns the active voice, the poll-queued flag, the fixed 8-entry deferred-ending array with its mutex and flag, and a nested `Engine : VoiceEngine` whose task lambdas capture the process-lifetime engine.
  - Public game-thread calls: `step()`, `onMenu()`, `stopTurn()` and `applyDeferredEnds()`. `engine()` is the seam passed to `VoicePlayer`; `setTurnOwner()` and `setPlayer()` are bound once at load.
  - The sound flags, priority, startup limit and duration slack are file-local constants. `VOICE_CACHE_DIR` and `VOICE_RESOURCE_PREFIX` are public class constants with the same values.
  - An ending task still calls the recovery callback (the plugin's `runDeferredGameWork`) before it settles its own ticket.
- **`plugin.cpp`:**
  - The voice section and `GameVoiceEngine` moved out. A file-local `globalVoice` pointer replaces the voice globals and hooks.
  - A temporary `ChatPanelVoiceOwner` adapter forwards to `chatOwnsVoice`, `chatVoiceStarted` and `chatVoiceEnded` until B5.
  - `GameVoice` is created and bound to the adapter before `RegisterListener`, so before any context or menu event and before `requests->start()`. `setPlayer()` replaces `globalVoicePlayer` at the same place.
  - `runDeferredGameWork` keeps its order: DOM-ready, then `globalVoice->applyDeferredEnds()`, then the chat check, then the render.
  - Lines went from 1,465 to 1,100. CRLF line endings are kept.
- **`CMakeLists.txt`:** adds only the three new files to the `chim` target.
- **Unchanged:** the portable `voice`, `chat` and `requests` sources, `Data/PrismaUI`, `PrismaUI_API.h`, log event names and reason codes.

### 19.2 Validation

- **Build:** the existing `b1-plugin-build` (Release) exited 0 with no compiler or linker warnings.
  - `chim.dll` is now `22439f47…` (before: `86054881…`). The same three exports remain: `SKSEPlugin_Load`, `SKSEPlugin_Query` and `SKSEPlugin_Version`.
  - `chim_probe.exe` was relinked (`93c7c6dc…`), because the portable `chat.cpp`, `requests.cpp` and `voice.cpp` had been changed at 14:29 by the recovery work, before this batch's snapshot. This batch did not touch them; they match the snapshot.
- **Moved code:** `tools\compare.py` normalizes the renames (`global*`/`deferredVoice*` to `member*`, `voice*` functions to the new methods, the chat calls to the seam, `this` in captures).
  - 11 of 14 moved bodies (including `ActiveVoice`, the three engine methods and the deferred-drain block) are token-identical.
  - The other 3 (`fenceFailure`, `step`, `settleEnded`) differ only by a null check of the turn owner: an unbound owner makes a chat voice fail closed as `cancelled` and skips the started/ended notices. Binding happens before any voice task can exist, so this changes no bound behaviour.
  - The string-literal multiset (code only) lost nothing and gained only `#include` paths.
- **Task safety:** 7 `AddTask` sites and 7 `catch (...)` blocks before and after (3 of each in `GameVoice.cpp`). The poll-queued flag, enqueue-failure reasons (`voice_start`, `voice_poll`, `voice_ended`, `voice_ended_oldest_dropped`) and the no-task-interface fallbacks are unchanged.
- **Globals:** the new files have no `extern`, no `global` names and no tabs.
- **Untouched files:** every file outside `CMakeLists.txt`, `plugin.cpp` and the three new files matches its snapshot hash, including `Data/PrismaUI` and `PrismaUI_API.h`. `git status --short` differs only by `?? src/features/`.
- **Seam probe** (`probe\`): `/W4` with no warnings, three identical runs, 36/36 checks.
  - It compiles the live `GameVoice.cpp`, `GameState.cpp` and `DisplayText.cpp` with the real `GameContext`, `VoiceTicket` and `isChatTurn` from `chim_transport.lib`, stand-in RE/SKSE objects, a fake `VoiceTurnOwner` and a recording recovery callback.
  - Covers: unbound owner fails closed; chat ownership asked through the seam; sound flags `0x1A`, priority 128 and follow node; one outstanding poll, re-queued after it ran and after a failed queue; lost ownership stops the voice; `stopTurn` for its own turn only; menu mapping (non-blocking ignored, blocking `cancelled`, Main Menu `context_changed`); a late older start never stops a newer voice; start failures; 10 failed endings keep the 8 newest, report 2 drops and settle oldest-kept first, once; the recovery callback runs before a queued ending's own settlement; a forced ending stops the active handle.
  - First run: one probe expectation was wrong (`VoiceTicket::finish(true)` without observed playback settles as `playback_failed` by the portable ticket's rule); the probe now reads the ticket's own result. Not a code defect.
- **Not verified:**
  - The adapter forwards were checked by reading only.
  - Real engine sound calls, `ActorTargeting` and SKSE task timing were not exercised; nothing ran in Skyrim, SKSE or PrismaUI.
  - The `chim.dll` also contains the earlier recovery changes, so it is not a B4-only artifact.

### 19.3 Coding standards check

- **Rules checked:** purpose comment on every new file and a comment on every method; PascalCase types, camelCase methods, UPPER_SNAKE_CASE constants, `member` and `arg` prefixes (the two moved `ticket` parameters became `argTicket`); four-space indentation, same-line braces and CRLF endings like the other new files; no nested ternaries (the moved menu and fence ternaries are single-level and unchanged); copying deleted; thread affinity documented per method; no lock held across engine, chat or log calls (unchanged).
- **Remaining deviations:**
  - The temporary `ChatPanelPresenter` and `ChatPanelVoiceOwner` adapters and the file-local `globalGameState` and `globalVoice` pointers stay in `plugin.cpp` until B5 and B6.
  - `<array>`, `<cmath>` and `<optional>` are still included in `plugin.cpp` although their last uses may have moved; left to avoid unrelated churn.
  - The open 3.7 gaps: chat panel, event sinks and deferred recovery (B5–B6).

## 20. Separation 4 — chat panel, B5 of 3.7 (2026-10-19)

### 20.1 Changes

- **New `src/features/chat/ChatPanel.h/.cpp`:** `chim::ChatPanel` owns the chat panel state (`ChatState` and its mutex), the PrismaUI API, view, focus and DOM-ready state, the chat key (a nested `KeySink` holding a reference to its panel), page commands (at most 4 queued), worker results, and the owed render, check and DOM-ready flags.
  - It implements `ChatTurnPresenter` and `VoiceTurnOwner` directly, which removes the temporary `ChatPanelPresenter` and `ChatPanelVoiceOwner` adapters.
  - **Dependencies:** `GameState&`, `GameContext&`, `GameVoice&`, `Log&` and the recovery callback come through the constructor. `setWorker(ChatWorker*)` is nullable and set once at plugin load after the worker starts, as `globalChatWorker` was.
  - **Callbacks:** PrismaUI's DOM-ready and JS-listener callbacks and the `GameContext` change listener are plain function pointers. Three private static callbacks reach the one instance through a private `memberInstance` that the constructor sets at plugin load, before `init()` registers any of them. There are no public mutable globals.
  - **Recovery:** split into `applyDeferredDomReady()`, `applyDeferredCheck()` and `applyDeferredRender()`. `runDeferredGameWork()` stays in `plugin.cpp` (B6) and keeps the order DOM-ready, voice endings, context check, render.
  - **Lifetime:** created once with `new` and never destroyed, like the other plugin objects. There is no destructor teardown, and copying is deleted.
- **`plugin.cpp` (1,100 → 265 lines):**
  - The chat section and both adapters are removed. The Prisma/Windows include block and the `DisplayText`/`ActorTargeting` includes moved with the code.
  - Its file-local `globalChatPanel` is created right after `GameVoice` and bound with `setTurnOwner`, before `RegisterListener`. It is passed to `GameDialogueSource` as the presenter and receives `ChatWorker` results through a captureless lambda.
  - `updateContext`, `MenuSink` and `onSkseMessage` call `checkContext`, `onMenu` and `init`. Event sinks, the SKSE message handler and recovery ordering remain in `plugin.cpp` for B6.
- **`CMakeLists.txt`:** adds only the two new source lines.
- **`GameVoice.h`, comment only (separation-3 review minor issues):**
  - `Engine::start` now says a failed `AddTask` logs, but a missing SKSE task interface returns false without a log line.
  - The deferred-ends array comment now says that storage is never allocated, but the failure report `deferEnd()` writes afterwards may still allocate.
  - The code tokens of `GameVoice.h/.cpp`, `VoiceTurnOwner.h` and `ChatTurnPresenter.h` are identical to the snapshot.
- **Unchanged:** the portable `chat`, `voice` and `requests` sources, `Data/PrismaUI`, `PrismaUI_API.h`, the view path, the JS function names, log event names, reason codes and user-facing text.

### 20.2 Validation

Evidence is in `D:\build\chim4-recovery-separation-20261019\separation-4`. The snapshot taken before the batch is in `before\`.

- **Build:** the existing `b1-plugin-build` Release `chim` and `chim_probe` targets exited 0 with no compiler or linker warnings.
  - `chim.dll` is now `a26f5903…` (separation 3: `22439f47…`). The same three exports remain: `SKSEPlugin_Load`, `SKSEPlugin_Query` and `SKSEPlugin_Version`.
  - `chim_probe.exe` was up to date and not relinked (`93c7c6dc…`, unchanged).
- **Moved code:** `tools\parity.py` maps the renames (`global*`/`chat*Owed`/`chatDomReadyDeferred` to `member*`, `chat*` functions to the methods, `runDeferredGameWork` to `memberRunDeferred`, `this` in lambda captures, and `chim::` qualifiers dropped inside `namespace chim`).
  - 25 of 26 moved bodies, including the key sink, are token-identical.
  - `chatInit` → `init` differs only because its function-local `static ChatKeySink` became the member `memberKeySink` (`parity-init-diff.txt`).
  - The code-only string-literal multiset across the plugin, chat and voice files lost nothing and gained only `#include` paths.
- **Task safety:** 4 `AddTask` sites and 4 `catch (...)` blocks in `ChatPanel.cpp`, the same as the old chat section. The queued flags, the 4-command bound, the enqueue-failure reasons (`chat_render`, `chat_context_check`, `chat_command`, `chat_dom_ready`) and the no-task-interface fallbacks are unchanged.
- **Globals and hashes:**
  - `ChatPanel.h` has no `extern` or `global` names, and neither new file has tabs.
  - `PrismaUI_API.h`, `Data/PrismaUI`, and the portable `chat`, `voice` and `requests` files match their snapshot hashes.
  - `git status --short` is unchanged, because `src/features/` was already untracked.
  - In `plugin.cpp`, the number of lines containing `RE::` dropped from 34 to 15 (individual `RE::` occurrences: 48 to 23).
- **Not verified:**
  - No stand-in seam probe was built for `ChatPanel`. That would need stand-ins for PrismaUI, crosshair, input and notification objects, which is beyond this batch. The evidence is token parity and the real build only.
  - Nothing ran in Skyrim, SKSE or PrismaUI. Focus, key handling, lock order with the context claim, and task timing are unverified in game.
  - `chim.dll` also contains the earlier recovery and separation changes.

### 20.3 Coding standards check

- **Rules checked:**
  - A purpose comment on both new files and a comment on every method, including the three recovery methods and the static callbacks.
  - PascalCase types; camelCase methods; UPPER_SNAKE_CASE constants; `member`/`arg` prefixes (`chatDomReady`'s `view` parameter became `argView`).
  - Four-space indentation, same-line braces and CRLF line endings, like `plugin.cpp`, `GameVoice.cpp` and `SkseTasks.cpp`.
  - No new nested ternaries.
  - Copying deleted; thread affinity documented per method.
  - `memberMutex` is never held across Prisma, worker, voice or log calls. Lock order inside `present()` (panel mutex, then the `GameContext` claim) is unchanged.
- **Renames to avoid shadowing:** `open` and `command` became `openPanel` and `applyCommand`, so the moved locals `open` and `command` keep their names.
- **Remaining deviations:**
  - The file-local `globalGameState`, `globalVoice`, `globalChatPanel` and `globalChatKey` pointers and values stay in `plugin.cpp` until B6.
  - Several standard headers in `plugin.cpp` (`<algorithm>`, `<array>`, `<cmath>`, `<cstdio>`, `<cstring>`, `<deque>`, `<optional>`, `<random>`) may no longer be used there; they were left to avoid unrelated churn.
  - `ChatTurnPresenter.h` stays in `src/skyrim/`, unmoved.
  - The open 3.7 gap is the event sinks and recovery ordering (B6).

## 21. Separation 5 — game events and recovery, B6 of 3.7 (2026-10-19)

### 21.1 Changes

- **New `src/skyrim/GameEvents.h/.cpp`:** `chim::GameEvents` owns the SKSE message handling, the menu and player-cell sinks, `updateContext` and the recovery step that `plugin.cpp` kept after B5.
  - **Dependencies:** `GameState&`, `GameContext&`, `ChatPanel&`, `GameVoice&`, `Log&` and the chat key come through the constructor. `setPublisher(ContextPublisher*)` is nullable and set once at plugin load, before the publisher starts, as `globalPublisher` was.
  - **Sinks:** the nested `MenuSink` and `PlayerCellSink` hold a reference to their owner and are members (they were function-local statics). DataLoaded still registers each at most once.
  - **Entry points:** `onSkseMessage` (the SKSE listener) and `runDeferredGameWork` (the recovery step `GameVoice` and `ChatPanel` receive) are static. Both reach the one instance through a private `memberInstance` that the constructor sets. Both do nothing before the instance exists, and `onSkseMessage` also ignores a null message. There are no public mutable globals.
  - **Construction order:** `GameVoice` and `ChatPanel` are created with the static recovery step, the voice is bound to the panel, and then `GameEvents` is created. This binds the step before `RegisterListener` or any worker starts.
  - **Order kept:**
    - Recovery runs DOM-ready, then voice endings, then the context check, then the render.
    - A context change calls the chat check, then the voice step.
    - A menu event runs recovery, then the menu flags and context, then the chat panel, then the voice.
    - DataLoaded registers the sinks and then initialises the chat panel.
    - Every engine call still runs on the game thread.
  - **Lifetime:** created once with `new` and never destroyed. There is no destructor teardown, and copying is deleted.
- **`plugin.cpp` (265 → 109 lines):** now only startup wiring. The anonymous namespace, all `global*` pointers, `globalChatKey` and the unused standard headers are removed (only `<string>` remains). Local `static` pointers replace the globals, and the captureless `ChatWorker` lambda uses the `chatPanel` static.
  - Unchanged: failure policies (`return false` for a missing log directory or log file; `requests_disabled`, `voice_disabled` and `plugin_transport_disabled`), worker start and binding order, and every log string.
- **`CMakeLists.txt`:** adds only the two new source lines.
- **Unchanged:** `ChatPanel`, `GameVoice`, the portable `chat`, `voice`, `requests`, `context` and `transport` sources, `Data/PrismaUI` and `PrismaUI_API.h`.
- **Section 20 corrections (B5 review):** 20.3 now says CRLF line endings. 20.2 now says the 34 → 15 figure counts lines containing `RE::` (occurrences: 48 → 23). The same wording in sections 18 and 19.3 was corrected to CRLF in the final comments-only pass.

### 21.2 Validation

Evidence is in `D:\build\chim4-recovery-separation-20261019\separation-5`. The snapshot taken before the batch is in `before\`.

- **Build:** the existing `b1-plugin-build` Release `chim` and `chim_probe` targets exited 0 with no compiler or linker warnings.
  - `chim.dll` is now `19e22b41…`. The same three exports remain: `SKSEPlugin_Load`, `SKSEPlugin_Query` and `SKSEPlugin_Version`.
  - `chim_probe.exe` was not relinked (`93c7c6dc…`, unchanged).
- **Moved code (`tools\parity5.py`):** this maps `global*` to `member*` (and `memberOwner.` inside the sinks), `argMsg->` to `argMsg.`, and `runDeferredGameWork()` to `applyDeferredWork()`.
  - Token-identical: the menu sink, the SKSE message switch and the recovery step.
  - `updateContext` and the cell sink differ only by the removed `globalContext` null checks, because the context is now a reference that always exists.
  - `registerEventSinks` differs only by the removed function-local `static` sinks, which are now members.
  - The string-literal multiset lost nothing and gained only the `"skyrim/GameEvents.h"` include path.
- **Stand-in probe (`probe\`):** compiles the live `GameEvents.cpp` and `GameState.cpp` with `/W4` (no warnings). It uses the real `GameContext` and `Log` from `chim_transport.lib`, stub RE/SKSE types, and recording `ChatPanel`/`GameVoice` stand-ins that shadow the real headers. Three identical runs passed 20/20 checks.
  - Covers: unbound entry points do nothing; both stored recovery pointers run DOM-ready, voice endings, check, render; null message and null menu event are ignored; DataLoaded registers one sink of each kind and then calls `init` with the configured key; PreLoad, PostLoad and NewGame force a revision with the chat check before the voice step; Main Menu and loading menus run recovery, then the context, then the chat and voice menu handlers; other menus cause no revision; cell entry moves the revision only when ready and for a new cell, and ignores leave events.
- **Hashes and status:** only `CMakeLists.txt`, `plugin.cpp`, this report and the two new files changed. `git status --short` is unchanged, because `src/skyrim/` was already untracked. `PrismaUI_API.h`, `Data/PrismaUI`, `ChatPanel`, `GameVoice` and the portable sources match their snapshot hashes.
- **Not verified:**
  - The probe does not use the real `ChatPanel`, `GameVoice`, `ContextPublisher::wake`, CommonLibSSE event dispatch or SKSE listener registration.
  - The B5 `parity.py` limitation (it hides the `chatInit` diff) is still disclosed and was not changed.
  - Nothing ran in Skyrim, SKSE or PrismaUI.
  - `chim.dll` also contains the earlier recovery and separation changes.

### 21.3 Coding standards check

- **Rules checked:**
  - Purpose comments on both new files and the rewritten `plugin.cpp`. A comment on every method, including the static entry points and the sink methods.
  - PascalCase types; camelCase methods; `member`/`arg` prefixes.
  - Four-space indentation, same-line braces, CRLF line endings and no tabs.
  - No new nested ternaries (the moved single-level ternaries are unchanged).
  - Copying deleted; thread affinity documented.
  - No new locks.
- **Remaining deviations:**
  - `memberPublisher` is a plain pointer written at plugin load and read on the game thread, like `globalPublisher` before. The write happens before SKSE sends DataLoaded.
  - The private static `memberInstance` follows the `SkseTasks` and `ChatPanel` pattern. It is a deliberate exception for the plain-function-pointer callbacks.
  - `ChatTurnPresenter.h` stays in `src/skyrim/`, unmoved.
- **3.7 status:** chat panel, voice, event sinks and recovery ordering are now separated from `plugin.cpp`.

## 22. S16 final recovery correction and review reconciliation (2026-10-19)

This section supersedes earlier open recovery/separation status above while preserving the dated evidence. The scoped implementation is complete locally; no game, deployment, commit, push or PR occurred.

### Recovery correction and limits (section 16 follow-up)

Each abandonAfterAbort body now places setup, ownership transfer and settlement inside its outer catch-all. Ordinary throwing setup failures are contained, the stop flag remains set and a recovery error is logged. This is best-effort recovery, not a no-terminate guarantee: MSVC Debug noexcept string moves can allocate and terminate, including the chat optional swap and result move. Broken locks or allocation failures can leave work unsettled. Queued unfetched request IDs are logged/dropped and expire server-side rather than being fetched or replayed without verified fences. No worker restart is added.

Authoritative corrected scratch outputs are recovery-fix/release/run-final3 and recovery-fix/debug/run-final3, failures=0 and exit 0. They cover preservation of an already-spoken active outcome, single report/completion and sequential accepted-before/refused-after cases. Debug voice/request setup coverage is one small-allocation fault. The Release chat sweep fired zero faults and the Debug chat sweep ran zero iterations. The submission/dispatch race window remains untested. A real chat abort was injected; voice/request recovery was called directly.

Historical failed runs remain disclosed in recovery-fix/NOTES.txt: 14:12 and 14:17 Debug setup hangs and 14:21 Debug chat termination. The timeout-guarded command denied by tool review never ran; a different command produced final3. The initial recovery review did not close these evidence gaps. recovery-fix-review.json blocked on the overbroad guarantee and incomplete failure history; recovery-final-review.json passed after correction.

### Feature ownership and final reviews

- Shared infrastructure, capture, game voice, chat panel and event/recovery coordination each received a separate independent Opus 5.5 review: separation-1-review.json through separation-5-review.json, all PASS.
- GameEvents owns load/menu/cell events and deferred ordering; ChatPanel owns UI state/callbacks; GameVoice owns engine playback; GameCapture owns capture. plugin.cpp is 109 lines of startup wiring. Process-lifetime owners and narrow interfaces replace the former feature globals. DBManager and MessageManager ownership in ChimServer remains unchanged.
- The final integrated review passed. Minor comment corrections clarify publisher binding before start and the Debug recovery limitation in all three worker-entry comments. final-comments-review.json passed; executable tokens are unchanged. Sections 18/19 line-ending claims are corrected to CRLF.
- Codex independently reran the Release build and 20-check event probe, previously reran the corrected Release recovery probe, and checked preservation against the turn-start baseline. The initial direct cmake command was unavailable on PATH and ran no build; the existing vcvars build command then passed.
- Supplied standards, Prisma SDK and UI assets are unchanged. No baseline file was lost. The final DLL/probe hashes and full evidence index are in D:/build/chim4-recovery-separation-20261019/RESULTS.md.

### Evidence boundary

Stand-in checks do not verify real Skyrim audio, focus, input, SKSE task timing or event dispatch. Chat extraction has build/token-comparison evidence but no stand-in interaction test. OOM and broken-lock guarantees and concurrency race-window coverage remain limited as above. Nothing was deployed; source remains CHIM_4 unstable at f36cdee4ce75c3e51c07e0ac7c089db9144fcf6a plus preserved uncommitted work.


## S83 — 2026-10-24: bounded push-to-talk own-source review

Reviewed new VoiceInput/TranscriptionHttp/VoiceClock and WinMmCapture classes, their game-thread ChatPanel integration, startup binding/Controls projection, chat snapshot/draft metadata, plugin/deferred wiring and build dependency. Purpose/method comments, camelCase/UPPER_SNAKE_CASE, same-line braces/four spaces, class/resource ownership, callback/worker exception handling and no I/O/joins under game/Prisma/loader locks checked. WinMM cleanup uncertainty preserves bounded driver-owned storage and blocks reuse; no fabricated unload hook. Injectable capture/API table/clock/transport and shared sameOwner gate are narrow regression/resource/ownership seams, not a generic audio framework. Existing DisplayText/ActorTargeting/ChatWorker/delivery owners retained; no moved files or legacy recorder copy.

All new capture/encoding/network work is off the game thread; engine/provenance/Prisma reads remain game-thread only; an OS-only foreground-process guard also runs on the active watcher so a paused game cannot leave capture running. Worker locks do not cover callbacks or network. Native consumes once before submission; original metadata/context/actor fences are rechecked and no transcript retargets. DefaultVoice unbound, Chat/Menu priority, no new native page commands or key writer. Native history appends only after existing acceptance; voice-origin line metadata preserves typed drafts. Unknown provider/errors are bounded categories, not raw diagnostics. Final review added an STT-only Unicode whitespace check matching the server, without changing typed-chat validation, and ensured external stop clears pending slots before restart.

Compiled fake lifecycle/clock/driver/config/wire probes, exact-source browser/draft checks, compiled Windows-to-WSL synthetic HTTP and Release x64 build evidence live outside source in D:/build/chim4-campaign/s83. No new product test files. Build/runtime/fake/game/quality evidence remain distinct; actual game/device/driver/live provider qualification is still open. Existing historical repository gaps are not waived or mass-reformatted.

## S98 — 2026-10-24: typed native narrator text own-source review

Checked the supplied PHP/C++ standards against the scoped diff: existing DBManager/MessageManager gateways, shared native provider/settings/context/receipts, purpose/method comments, same-line braces/four spaces, naming, bounded worker/catalog ownership, exception handling, game-thread-only engine/Prisma work, callback lifetimes and native admission lock order. No moved files, provider calls inside transactions, generic persona/audio framework or committed test harness. Portable transport remains C++17; the plugin retains its configured C++ standard. New conditional schema and trigger preserve placed NPC rows and immutable narrator targets. Existing historical formatting gaps are not waived or broadly reformatted.

Own review corrected native/page reason mismatch, mixed physical selector data, the actual narrator POST path, receipt action-lookup exception containment, and refusal-copy ordering. Source/build/fixture/browser/extracted controller evidence is separate from actual game/device proof. Claude UI quota was already exhausted; the authorized Codex fallback ran without retry. External regression evidence and limitations are indexed in D:/build/chim4-campaign/s98; protocol and remaining native test gates are in docs/s98-native-narrator-text.md.

## S99 — 2026-10-24: startup Prisma appearance own-source review

Checked the supplied standards against the bounded client diff: purpose/method comments, class ownership, four-space/same-line braces, immutable startup state, fixed serialization labels and numeric bounds, independent invalid-setting defaults, existing game-thread render boundaries and error paths, no raw configuration interpolation or JSON/HTTP dependency added to plugin config, and no commands/network/storage/focus/input handlers in shared appearance code. One shared CSS/JS pair serves four existing pages; no copied views, third-party art or layout redesign. Existing native commands, keys, target/session security, voice/PTT/AUTO and backend source are unchanged. Original styles remain outside the opt-in palette, with only default-equivalent surface-alpha variables added. Startup selection is real INI configuration; Settings is read-only and clearly requires restart. No hot-edit or automatic UI-mod detection claim.

Release/config/wire, exact-source default pixel comparisons, both-theme/opacity/desktop/narrow and PTT/AUTO/narrator/error/disabled/focus checks, plus Settings/normal-text palette contrast evidence are external under D:/build/chim4-campaign/s99. Native engine/Ultralight, live input and in-game rendering remain unqualified; existing passive-view page reload gets appearance on its next render. Earlier compile failure exposed the plugin-only dependency boundary: serialization now uses only fixed ASCII labels and a revalidated integer, not raw INI or an added HTTP library. Claude quota fallback was already established; Codex implemented and reviewed without retry. No new product test files, backend changes or deployment.

## S100 — 2026-10-24: source package and authoring inventory own-source review

Reviewed the actual Python standard-library tooling/spec/docs diff against applicable ownership/readability/error-handling principles: purpose and method docstrings, explicit class/CLI boundaries, bounded canonical input selection, typed/schema checks, source/dependency fences, raw Git blobs instead of archive/worktree line endings, fixed source/DLL/toolchain identity and hashes, exact filename case, Windows aliases/alternate streams, path containment/reparse rejection, exclusive destination writes and completion manifest last. No recursive deletion, installed writes, shell-built commands, provider/credential reads or game/compiler/editor invocation. CMake/native/Data runtime sources stay unchanged; existing source layout and old assets/save references are preserved. Generated PEX/cache output is ignored; an authoritative reviewed ESP is intentionally not blanket-ignored.

The real CMake DLL target, current plugin-free stage, dry-run/repeated manifest/SHA/size readbacks and external private-file/path/provenance/optional-refusal probes were exercised. No new product test files or throwaway Papyrus/ESP were created. Optional artifact admission verifies declared source/tool/import/output/review bytes only; positive compiler/record/gameplay qualification remains absent and documented. Local installed tool hashes/versions are inventory, not toolchain entitlement or editor/authoring proof. The first probe's non-build-root expectation was wrong because its path was inside D:/build; corrected in the external probe, with failed evidence preserved, without weakening product containment. No UI source/design work or Claude pass was needed. Full evidence/limits are task-local under D:/build/chim4-campaign/s100.

## P3a — 2026-10-26: game-thread reply presentation ordering own-source review

Scope: `src/skyrim/GameCapture.cpp` and `src/skyrim/GameCapture.h` only. No change to GameTaskDispatcher, ChatPanel, menus, F9, GameVoice, speaker/lipsync, requests.cpp, plugin.cpp, CMake or SDK files.

- **presentDialogue:** after the existing fences and deadline, the game-thread task now looks up the player and the target first and refuses a missing player, missing or non-actor target, or the player as target with `TARGET_UNAVAILABLE`. It then checks `IsDead/IsDisabled/IsDeleted/Is3DLoaded/GetParentCell`, then reach, and only then reads plugin/local FormID provenance (`TARGET_CHANGED`). This matches captureDialogue's order, so plugin file and position are never read from a dead, disabled, deleted or unloaded reference. Single-failure codes are unchanged and remain allowlisted. Behaviour change: when a target is both unavailable/out of reach and has changed provenance, `TARGET_UNAVAILABLE` now wins over `TARGET_CHANGED`; a missing actor cell, previously refused inside `targetReach`, is now refused one step earlier with the same code. The chat-panel handoff, presentation claim and console/HUD output below the checks are unchanged.
- **presentNarratorTurn:** the inline task body moved to the private game-thread method `presentNarratorText`, declared next to the other presentation helpers. Check order, side-effect order and error mapping are identical: instance → load/blocking menu/context → deadline → panel ownership (`CANCELLED`) → `beginTurn` (`TURN_SUPERSEDED`) → `presentNarrator`; DONE/NOT_RUN/BUSY/SCHEDULE_FAILED/other map as before. Parameters are renamed to the header's `arg*` names. The single-use method is justified as the game-thread callback boundary, matching `presentDialogue`/`present`.
- **Thread/lifetime:** raw `RE::Actor*`/`PlayerCharacter*` pointers are used only within one game-thread task run and are never stored or passed to worker callbacks. Task lambdas capture copies plus the process-lifetime `this`. No new locks.

**Coding standards check:** purpose comment on the non-obvious availability-before-provenance order; method comments on the new declaration and definition; camelCase and `arg`/`member` naming; four spaces, same-line braces, multi-line braced `if`s replacing the former one-line `if`s; CRLF and no tabs; explicit refusal codes; game-thread affinity and ownership as above. Validation performed by the implementer: full diff review and `git diff --check`. At authoring time the implementer ran no build, test or runtime. Codex then separately built Release targets `chim` and `chim_probe` with the existing off-repo `D:/build/chim4-feedback-url-client/bp.cmd` (vcvars64 + `cmake --build`), exit 0, producing `chim.dll` (PE x64, machine 0x8664, SHA256 `0331D181B58B37F4289C92068CF91BEFE36FE8073861B507FCE827608779917D`) and `chim_probe.exe`; this is build evidence only, not runtime or in-game validation. No repo test covers GameCapture.

**Open / unverified:** `plugin.cpp` starts the browser thread before `GameEvents` exists, and that object's pointer is a plain static read by deferred game work; whether the browser callback can reach it before construction is unverified and unchanged here. Ordering addressed in P3b below. Tyler's crash on talking to an NPC is unconfirmed and unreproduced; this change is defensive ordering and is not claimed to fix it. No in-game, deployed or runtime validation.

## P3b — 2026-10-26: browser shortcut start ordering own-source review

Scope: `src/plugin.cpp` startup order only. No change to BrowserShortcut, GameEvents, MasterMenu, CMake, input/menu commands, F9, speaker/audio or SDK files.

- **Order:** `browserShortcut->start()` moved from directly after construction to directly after the process-lifetime `GameEvents` is constructed (which sets its static instance pointer). The shortcut is now wired into MasterMenu (`setBrowserShortcut`) before start; formerly it was wired after start. This is a benign order change because that member is read only on the game thread. Start still precedes SKSE listener registration and every later worker. Configuration, setters, listener, request worker and failure behaviour keep their original order otherwise.
- **Why reorder:** to align startup with GameEvents's documented ownership order, under which its static instance is set before any worker starts (`GameEvents.h`, `GameEvents.cpp`); the former order started the browser worker first. The former order was not shown to drop or leave owed work unserviced: the browser notifier never reads the `GameEvents` pointer, owed flags (`memberBrowserOwed`, `memberDetailsOwed`) stay set until a game-thread drain clears them, and every drain runs after `DataLoaded`, by which point `GameEvents` already existed in either order. No race or CTD was reproduced; this is defensive ordering and is not claimed to fix any crash. Normal behaviour is otherwise unchanged.

**Coding standards check:** one purpose comment on the ordering; no new functions or identifiers; four spaces, CRLF, no tabs; process-lifetime ownership and thread start/failure handling unchanged. Validation by the implementer: diff inspection, `git diff --check`, and a source-order assertion that `new chim::GameEvents` precedes `browserShortcut->start()`, which precedes `RegisterListener`, with `setBrowserShortcut` before start. No build, test or runtime by the implementer. Separate build evidence: after the comment/documentation wording correction, Codex reran the existing `D:/build/chim4-feedback-url-client/bp.cmd` on the exact current source; Visual Studio 2022 x64 Release `chim` and `chim_probe` built with exit 0. The resulting `chim.dll` has PE machine `0x8664` and SHA256 `790D288331CA987FBC908E0A99D50129A149C3AACEEDD7BD7945E43F738EDB55`. This is build evidence only, not runtime, in-game or CTD proof.

**Open / unverified:** no in-game, deployed or runtime validation. Tyler's NPC-talk crash remains unconfirmed and unreproduced.

## P3c — 2026-10-26: unbound Menu default and Chat header Menu button own-source review

Scope: `src/core/PluginConfig.h/.cpp` (default and comments), `src/features/menu/MenuMessages.h`, `src/features/menu/MasterMenu.h/.cpp`, `src/features/chat/ChatPanel.h/.cpp`, `src/chat.h/.cpp`, `Data/PrismaUI/views/CHIM4/chat.html/.css/.js`, `menu.html`, `menu.js`, `Data/SKSE/Plugins/chim.ini` and `docs/native-controls.md`. No change to `plugin.cpp`, GameEvents, ControlMap, game voice, server protocol, themes, CMake or SDK files. Historical stage docs (s28) are left as written.

- **Default:** `DEFAULT_MENU_KEY` is 0 and `menuBinding` defaults to `{0, 0, default, UNBOUND}`, mirroring Voice; the MasterMenu and MenuMessages snapshot defaults and the `menu.js` default check match. F9 (67) is Skyrim's Quickload. The INI parser is unchanged, so an explicit `ToggleKey=67`, a duplicate-chat-key collision and an invalid value behave as before. Side effect: a Voice, Manual or MuteKey of 67 no longer collides with an implicit menu key.
- **View without a key:** `MasterMenu::init` always creates the view when PrismaUI is present and registers the key sink only for a bound menu or activation key (`menu_key_unbound` log otherwise). No fallback key. The chat panel receives the opener only after the view exists.
- **Menu button:** one `open_menu` chat command carrying only the session, and a `canOpenMenu` snapshot field (true only with an opener and an idle panel: no active, cancelling, worker or voice turn, no busy recorder, no held or pending push-to-talk). `ChatPanel::openMasterMenu` runs on the game thread after `applyCommand` matched the session, checks idle, context revision/ready, load generation, game loaded and no blocking menu, queues one task and only then closes the panel. A refusal or a task that cannot be queued keeps the panel open with an error; nothing is retried. The task calls `MasterMenu::openFromChat`, which runs deferred work and refuses an open menu, a changed context/load or another focused view before the existing `openMenu()` and its checks. The link is a plain function pointer set from MasterMenu, which already includes ChatPanel, so no new include cycle and no `plugin.cpp` change.
- **Page:** visible "Menu" button in the existing header next to ×, reusing `.btn` focus/disabled styles; the title ellipsizes so the header fits narrow widths. Hidden when an older DLL omits `canOpenMenu`; null-guarded for an older `chat.html`. A nonempty draft (whitespace included) is never discarded: the page shows an instruction and keeps focus in the input. Otherwise one command is sent and typing/Menu lock until native closes the panel or refuses (focus returns to the input), or until the existing 2.5 s guard expires with a message. Esc, Close, Cancel, PTT and drafts are unchanged.

**Coding standards check:** method comments on every new declaration and definition, two-line intent comments on the multi-step methods; camelCase methods, `arg`/`member` naming; four spaces, same-line braces, CRLF in C++ sources, no tabs; explicit refusals and logged enqueue failure; game-thread affinity for all Prisma/engine calls and the new opener field; memberMutex is not held across Prisma calls (idle state is read before render's own lock). Validation by the implementer: `git diff --check` (exit 0); `node --check` on `chat.js` and `menu.js`; an off-repo Node mock of `chat.js` (hidden/disabled/enabled states, draft kept with instruction and focus, exactly one `{action, session}` command, lock while pending, refusal unlock and focus return, guard-timeout unlock with no resend, Esc still closes, older `chat.html` safe); an off-repo extraction of `menu.js` `normalizeControls` (default 0 accepted, default 67 rejected, explicit 67/collision/invalid accepted); source assertions that `open_menu` is sent from one place and `setMenuOpener` is called once after view creation. No build, repo test or runtime by the implementer. Separate evidence by Codex: an external Visual Studio 2022 x64 Release build of `chim` and `chim_probe` exited 0; the resulting `chim.dll` SHA256 is `8A39AAC979BEAAA2398E79060AC746175ED89C26B335227B886A93007510583A`. An off-repo static Chrome preview at a 360px viewport reported `scrollWidth=360` (screenshot `D:/build/chim4-feedback-integration/p3c-static-preview/chat-cdp-360.png`). That preview is static page/browser evidence only, not Ultralight, PrismaUI or in-game rendering; the build is not runtime proof.

**Open / unverified:** no in-game, deployed or runtime validation: the Chat entry precondition (with Menu unbound by default, the Chat header route needs `ChatPanel::openPanel`'s running worker, ready connected context/clientId and eligible crosshair NPC, so without them only an explicit [Menu] ToggleKey reaches the menu, still subject to `MasterMenu::openMenu`'s checks), F9 Quickload behaviour without a default, the chat-to-menu focus handoff across one game-thread task, which crosshair target the menu captures after chat closes, Ultralight rendering of the header at narrow widths and both themes, controller/VR and screen readers. An older `menu.js` paired with the new DLL rejects the unbound default snapshot (mixed install only). An armed Open Mic that is listening counts as busy, so Menu stays disabled until it is disarmed or muted.

## P3d — 2026-10-26: speaker stop-uncertainty outcome own-source review

Scope: `src/voice.h` (VoiceTicket), `src/features/voice/VoiceTurnOwner.h`, `src/features/voice/GameVoice.cpp` (`stopHandle`, the `markPlayAttempted()` call before `Play()` in `startTicket`, the `deferEnd` drop call and `settleEnded`), `src/features/chat/ChatPanel.h/.cpp` (`voiceEnded` only). No change to `voice.cpp`, `requests.cpp`, GameVoice.h, receipts, `classifyVoice`, VoiceOutputGate, settings, protocol, page files, CMake or SDK files.

- **Mouth animation: not implemented (blocked).** Provenance: the independent read-only design `D:/build/chim4-feedback-integration/P3D-SPEAKER-DESIGN-RESULT.json` (claude-opus-5-5, no edits) found that the pinned CommonLibSSE-NG (`b93280e8`) exposes `BSFaceGenAnimationData` keyframes and lock but gives no reliable vanilla lip-sync owner signal, does not show which keyframe channel vanilla writes, does not document how a write takes effect (`Reset()` also clears other mods' modifiers) and has no proven VR layout. Without those, "skip while vanilla owns the actor" and "release only our still-owned channels" cannot be implemented honestly. No face writes, actor talking-state reads or other engine calls were added. This stays blocked until one of these is settled by a cited SDK symbol or an authorized in-game observation.
- **VoiceTicket:** `observeOutputStop` gains `argValidBefore` (the handle's `IsValid()` immediately before `Stop`). The output hold is marked uncertain under exactly the same condition as before (stop failed, handle invalid after Stop, or still playing), including for an already-invalid or never-played handle. Only when that condition holds, `argValidBefore` is true and the new `markPlayAttempted()` flag is set does it also set the atomic `memberStopUncertain`; there is no longer a single unconditional condition for both. `markPlayAttempted()` is called on the game thread immediately before `Play()`, so the `Play()`-failed stop can be reported (when the handle was valid before Stop) and the two pre-`Play` refusal stops (cancelled/settled, fence failure) cannot. `stopUncertain()` reads the flag; it never clears. The deferred-ending drop calls `observeOutputStop(false, false, false, false)`: a dropped ending marks output-gate uncertainty only, never sets the panel flag, and never reaches the panel.
- **VoiceTurnOwner:** `voiceEnded(turnId, bool spoken, reason)` is replaced by `voiceEnded(turnId, VoiceEnding, reason)` with `SPOKEN`, `NOT_SPOKEN` and `STOP_UNCERTAIN`, so failed content and an unconfirmed physical stop are separate facts. ChatPanel is the only implementer and GameVoice the only caller in this repository.
- **GameVoice::stopHandle / step:** `stopHandle` reads `IsValid()` before `Stop` (an existing SDK call; no new engine function). When `step()` classifies an already-invalid handle as not spoken (engine rejected or ended the sound), `endActive` still stops it and keeps the hold uncertain, but nothing is reported as `STOP_UNCERTAIN`; the panel shows the existing not-spoken message.
- **GameVoice::settleEnded:** a flagged ticket is reported as `STOP_UNCERTAIN` before the spoken check, so it is never shown as spoken. Every stop of a ticket's handle runs before its settlement: `endActive` and `startTicket` stop before `finish`, the worker reports only after `finish`, and the existing `step()` at the top of `settleEnded` stops a forced settle. Spoken versus not_spoken is otherwise derived exactly as before (`sequenceResult().value_or(spoken())`); `finish(true)` exists only on the natural-end path, which never stops the handle.
- **ChatPanel::voiceEnded:** the same owned-session/turn checks and state clearing; `STOP_UNCERTAIN` sets `error` with the neutral "CHIM could not confirm the reply sound stopped (reason)." (reason bounded to 40 characters, omitted when empty); it does not claim the reply was stopped or had played. `SPOKEN` and `NOT_SPOKEN` messages are unchanged.
- **Progressive limit (not a safety gap; resolved by P3g above):** per-line progressive tickets still return early in `settleEnded`, and the sequence ending ticket built by `VoicePlayer::endSequence` is a separate ticket that is never stopped, so an unconfirmed stop of a progressive line is not shown as `STOP_UNCERTAIN`; the panel shows the existing not_spoken message. It cannot show spoken: a stopped line always finishes not_spoken, which makes `RequestHandler` end the sequence not_spoken. Carrying line uncertainty to the sequence ending needs new state in GameVoice.h or the request worker, which was outside this batch. Output-hold safety is unchanged on this path.

**Coding standards check:** method comments on the new accessor, enum and changed methods, with intent comments on the stop-ordering argument; PascalCase enum, UPPER_SNAKE_CASE enumerators, camelCase method, `member`/`arg` naming; four spaces, same-line braces, CRLF, no tabs; no new single-use helper; `memberPlayAttempted` and `memberStopUncertain` are written and read on the game thread only; the drop path's output mark runs on the voice worker or request-dispatch thread under `memberDeferredMutex` and touches only the hold (its `argValidBefore` is false), and both flags are atomics so a concurrent read is still defined; no SDK call is made under any lock. Validation by the implementer: full diff review, `git diff --check` (exit 0), CRLF line counts on every changed file, and `git grep` showing every `voiceEnded` declaration, definition and call uses the new signature. No build, test or runtime by the implementer. The historical off-repo GameVoice probe described in section 19.2 used the old bool signature and would need updating if reused.

**Open / unverified:** no build by the implementer, and no in-game, deployed or runtime validation; there is no native proof of what the pinned `BSSoundHandle::Stop`/`IsValid` relocations mean. Whether `Stop` ever reports failure or leaves a playing handle in practice, and whether the new message appears, are unobserved. If the engine routinely invalidates a valid, playing handle on a successful stop, this message would appear on ordinary cancels of a playing reply, as the output hold already does today. Already-invalid handles and pre-`Play` refusals no longer surface the message but still keep the hold uncertain. Progressive lines were limited as described above until P3g. Mouth animation remains blocked as above.

# S38 — Native action client

Status, 22 October 2026: **batches 1–4 accepted for the planned offline scope.** Opus 5.5 built the work in small passes and independently reviewed the final bridge and integration evidence. Current source builds as x64 chim.dll and chim_probe.exe.

Built: strict action messages, duplicate prevention, server-confirmed bindings, one-use claims, bounded game-thread checks, result reporting and explicit probe-only simulation. Real Skyrim follow/look-at handlers are still unavailable; DLL capabilities remain fixed empty.

Verified: 97 protocol checks, 165 controlled worker checks, 85 bridge checks, and 30 real PHP/PostgreSQL/WebSocket integration checks. These are separate suites, not a gameplay total. The integration used fake model/TTS services and scripted game capture/speech receipts. Missing-target/load races were checked only in the controlled client suites. Reconnect during a still-running claim was not covered by the real-server run.

Preserved: all 87 original Prisma checkout files and all 192 server baseline files. No game launch, deployment, commit, push or PR. Client work is local on CHIM_4 codex/native-actions; ChimServer codex/action-system was read only.

Evidence: D:/build/chim4-native-actions/b3b-final-review/opus.json, b4-review/opus.json, b3b-fix/probe/, b4/out/run2/ and b4/RESULTS.md. The initial bridge fixture failure, compiler stall and integration assertion failure are retained in scratch evidence. The compiler recovered after regenerating its precompiled header; final builds passed. Batch 4 changed no product source.

The dated details below describe intermediate implementation checkpoints; this acceptance supersedes their pending-review and not-yet-tested statements.
Server reference: ChimServer `codex/action-system` at `D:/wt/chim4-actions` (read only), `docs/s37-actions.md`, `Core/ActionsManager/ActionsManager.php`, `MessageManager/MessageManager.php` (S37 section), `MessageManager/RelayTransport.php` and `src/NotifyServer.php`.

## Batches

- [x] **Batch 1: portable wire format and per-load ledger.** Accepted (the deadline wording was corrected in batch 2; accepted by the batch 2 review). `src/features/actions/ActionProtocol.h/.cpp`, registered in `chim_transport`. See below.
- [x] **Batch 2: interface and request path.** Accepted by the independent batch 2 review. `ActionSource` interface; `action.ready` → bounded request worker → exact checks → ledger → one claim → adapter → one result for a known outcome; registration once per accepted ready context through a `ContextPublisher` listener. See "Batch 2".
- [x] **Batch 3: game-thread bridge and explicit probe simulation.** Independently accepted; real game handlers remain disabled.
  - [x] **3a: safeguards before any adapter (independently accepted offline).** The batch 2 review's M1–M5 and L1–L4 in `ActionProtocol`, `ActionSource` and `RequestHandler`. M6 is wiring, so it is a rule for 3b. See "Batch 3a".
  - [x] **3b: the adapter and wiring.** An `ActionSource` implementation that offers only server-known NPCs, re-checks stop, client, revision, load, rids and provenance in one bounded game-thread task, plus a fake adapter in `chim_probe` and the CLI flows. The plugin and CLI install an adapter only here, with the M6 stop order.
- [x] **Batch 4: real-server offline integration and final review.** Compiled C++ probe against disposable ChimServer/PostgreSQL/WebSocket services with explicitly simulated actors. This matches the Google implementation checklist. Real Skyrim follow/look-at handlers and in-game verification are future work, outside this offline batch.

(Batch 2 and 3 scope was redefined on 22 October 2026: registration and result reporting moved into batch 2, the game bridge into batch 3.)

## Batch 1

### What it reads and builds

All of this follows the server code as read, not the architecture example.

- **`action.ready`** (`ActionProtocol::parseReady`). The relay forwards the posted message bytes unchanged as the frame's `data`, so the object must be exactly `{event, probe_id, action_id, game_instance_id, context_revision, load_generation}`:
  - `event` is `action.ready` and `probe_id` equals `action_id`.
  - `action_id` matches the server's `ACTION_ID_PATTERN` (the existing `validRequestId`) and is not `register`, `request` or `results`.
  - `game_instance_id` is 32 lowercase hex characters, `context_revision` is 1 to 2^53−1 and `load_generation` is 0 to 2^32−1. Floats, strings, booleans and negative numbers are refused.
  - A notification never authorizes running anything.
- **Local check** (`checkReadyContext`): same game instance, connected, ready, exactly the current context revision and load generation. The server claims only in that context, so a stale notification is dropped rather than spending its one claim.
- **Claim** (`claimPath`, `claimBody`): `POST /api/v1/game/actions/{action_id}/claim` with exactly `{game_instance_id, client_id, context_revision, load_generation}`.
- **Claim response** (`parseClaimResponse`):
  - A 200 must be exactly `{claimed: true, claim_token, execute, action}`.
  - `claim_token` must be 64 lowercase hex characters.
  - `execute` must be exactly `{action_id, action_type, actor_rid, target_rid, params, load_generation}`.
  - `action` must be exactly the 20 keys of `presentAction`, with schema `chim.action/2`.
  - Both blocks must name the claimed action and load. The record must name the claimed instance, client and context revision.
  - The record must be `dispatched` with no reason, result or end time, and its source must be `manual` or `ai`.
  - The two blocks must agree on type and parameters (compared as parsed JSON).
  - The type must be `chim:follow` or `chim:look_at`. Parameters are typed exactly as in the catalogue: `distance` is one of `near`, `normal` or `far`, and `duration_seconds` is an integer from 1 to 10.
  - Actor and target character IDs must be positive, safe and distinct. Both rids must be 8 uppercase hex, not zero, not FF and not the player `00000014`, and must differ.
  - Deadline: the server's own `created_at ≤ dispatched_at ≤ claimed_at`, `result_by − dispatched_at ≤ 60 000 ms` (+1 ms for `to_char` millisecond truncation), and a budget `result_by − claimed_at` from 1 to 60 000 ms. Because the budget is a difference of two server times, local and WSL clock offsets do not affect it.
    - **The caller adds the budget to its steady clock read immediately before sending the claim**, never to the time the response arrived. The server stamps `claimed_at` while it handles the claim, after the client sent it, so arrival plus the budget could be up to one claim round trip later than the real `result_by`.
    - From that, the caller subtracts the time it reserves for the result POST. The result is the latest moment the action may start.
    - If that moment has passed when the response arrives, the action is dropped: not run, not reported, never retried. (Corrected after the batch 1 review; see "Batch 1 corrections".)
  - Any non-200 is `REFUSED`, with the server's error code if it is one of the eleven claim refusals and `unexpected_refusal` otherwise. A malformed or mismatched 200 is `INVALID`. Neither returns a token. The header states that neither may ever be retried.
- **Result** (`buildResultBody`): exactly `{type: "game.action.result", action_id, claim_token, game_instance_id, client_id, load_generation, action, status, result | error}`.
  - The `action` echo `{action_type, actor_character_id, target_character_id, params}` is rebuilt from the typed request, so it equals the stored request.
  - `completed` gives `result {}` or `{message}`. `failed` gives `error {code, message}`, where `code` must be upper snake case of at most 48 characters.
  - Messages must be 1–256 code points of valid UTF-8 without C0 controls or DEL, as on the server. Invalid input returns an error code; nothing is truncated or repaired.
  - `gamets` and `gametm` are not sent.
- **Logging:** `logFields` gives action ID, type, rids, load and budget. It never includes the claim token, and no parse error echoes it.
- **Capabilities:** batch 1 had `implementedCapabilities()` return an empty list. Batch 2 removed it: capabilities now come only from an installed `ActionSource`, and none is installed.

### Per-load ledger (`ActionLedger`)

- **Ownership.** One thread (the request worker, from batch 2) owns it; it is not synchronized. Times come from the caller's steady clock.
- **Bounds.** At most `MAX_TRACKED = 64` actions per load generation.
- **Lifecycle.** `admit`, then `beginClaim` (once), then `recordClaimed` (once, with the local deadline), then `finish`. A duplicate `action_id` is refused in every state.
- **Retention.** An entry is kept at least 65 s after admission. That is longer than the server's 60 s result deadline counted from dispatch, which happens before the notification. A running entry is kept until its local deadline plus 5 s. Retention only grows.
- **When full,** only an admitted or finished entry past its retention is reused. Claiming and running entries are never removed. If nothing can be reused, the ledger answers `SATURATED`: losing an action is safe, running one twice is not.
- **Load changes.** A newer load generation clears the ledger, because the server ends every claimed action of an older load as `outcome_unknown` and fences its claims and results. A smaller generation is refused and the ledger is left unchanged.

### Checks (batch 1 only)

Evidence: `D:/build/chim4-native-actions/b1/`.

- **Baseline build.** The inherited dirty tree was built before any edit: configure exit 0, then `chim_transport` and `chim_probe` Release, exit 0, 0 warnings (`baseline-configure.log`, `baseline-build.log`). The configure used `-DCHIM_BUILD_PLUGIN=OFF`, the toolchain recorded in the S28 notes, `FETCHCONTENT_FULLY_DISCONNECTED=ON` and the cached httplib and nlohmann sources under `D:/build/chim4-notification-20261017/deps`.
- **Batch build.** The same targets were built after the change: exit 0 under `/W4 /permissive-`, 0 warnings. `ActionProtocol.cpp` was compiled (`b1-build.log`).
- **Scratch probe** `probe/action_probe.cpp` (outside the repository; `cl /std:c++17 /W4 /permissive-` against the built `chim_transport.lib`): **97 passed, 0 failed**, exit 0 (`probe/probe-run.log`). It covers:
  - `action.ready`: valid, extra or missing keys, probe mismatch, reserved and malformed IDs, out-of-range or float fences, an uppercase instance ID, truncated JSON and another event.
  - Each local-context refusal.
  - The exact claim path and body.
  - The claim response: valid `chim:follow` and `chim:look_at` (budget 59 510 ms); bad, extra, mistyped or disagreeing parameters; unknown or disagreeing types; extra or missing keys at all three levels; a bad token; another client, revision, load, action or schema; a record that is not dispatched, has ended or has an unknown source; self, null or zero targets; player, FF, lowercase, equal or null rids; a deadline over the TTL, a zero budget, a claim before dispatch, an invalid date and a wrong time format; tolerated millisecond rounding; a leap day.
  - Refusals: allowlisted, unknown and non-JSON bodies, and a truncated 200.
  - The result: exact `completed` and `failed` bodies; refused codes and messages, including a control character, 257 characters, overlong UTF-8 and a surrogate; 256 two-byte code points accepted.
  - Log fields without the token, and empty capabilities.
  - The ledger: no load, duplicate, single claim and single record, a finished action not readmitted, unknown IDs, wrong and backwards loads, saturation fail-closed, no reuse before retention, reuse after it, only admitted or finished entries reused, 63 claiming entries never evicted hours later, and a new load clearing it.
- **Format.** Neither new file contains a tab, CR or trailing space.
- **Source hashes.** `initial-hashes.txt`, `final-hashes.txt` and `changed-files.txt`. Only the files listed under "Changed files" changed.

### Changed files

- New: `src/features/actions/ActionProtocol.h`, `src/features/actions/ActionProtocol.cpp`, `docs/s38-native-actions.md`.
- `CMakeLists.txt`: one source line in `chim_transport` and its comment. It keeps the file's existing tabs (a known gap in `docs/coding-standards-review.md` §3.1).

### Coding standards check (batch 1)

- **Purpose comments.** Each new file starts with one.
- **Method comments.** Every method and helper has at least one comment line. The longer ones (`parseClaimResponse`, `parseServerTime`, `validMessage`, `admit`, `finish`) have two or more.
- **Naming and format.** PascalCase types, camelCase methods and variables, UPPER_SNAKE_CASE constants and enumerators, four spaces, braces on the same line. `NEAR_RANGE` and `FAR_RANGE` avoid the Windows `NEAR` and `FAR` macros. The existing `member` and `arg` prefixes are kept.
- **Ownership and threading.** `ActionProtocol` is stateless and pure. `ActionLedger` has a single owning thread, documented in the header. The batch has no game access and no I/O.
- **Error handling.** Every refusal returns a named reason. Nothing is silently repaired. A full ledger refuses instead of evicting.
- **Secrets.** The claim token is stored only in `ActionClaim` and the result body, and is never logged.
- **Justified exceptions:**
  - `CMakeLists.txt` keeps its tabs (§3.1).
  - Small helpers (`stringMember`, `lowerHex`, the rid check) duplicate private helpers in `requests.cpp`, which sit in an anonymous namespace. Sharing them would mean editing `requests.cpp` outside this batch.
- **No coding-standards review findings were resolved** by this batch.

### Limits

- **Not checked:** a real server, the relay, a claim over HTTP, the plugin build (`CHIM_BUILD_PLUGIN=OFF`; the DLL does not reference these files yet), Skyrim and concurrency.
- **Strictness.** The claim reader is tied to the current S37 `presentAction` key set. A server that adds a key will make every claim `INVALID`, and so not executable. That fails closed, but it means a coordinated change.
- **Saturation.** A `CLAIMING` entry left behind by a crashed worker is never reused, so repeated crashes in one load can saturate the ledger, which then refuses new actions.
- **Policy left to the caller (batch 2):** what to do with a short budget, and that a transport failure on the claim is treated as unknown and never retried. Batch 2 sets both rules:
  - The local start deadline is the steady time read just before the claim is sent, plus `resultBudgetMs`, minus the 3 000 ms result POST reserve.
  - An action whose start deadline has passed when the response arrives is dropped, not run and not reported. A lost claim is final.
- **Review:** rejected on the deadline wording, which is corrected below. Re-inspection is pending.

## Batch 1 corrections (made in batch 2)

- **Deadline wording (review blocker).** The `ActionClaim::resultBudgetMs` comment in `ActionProtocol.h` and the deadline bullet above now say:
  - the budget counts from the steady clock read immediately **before** the claim is sent, not from response arrival;
  - the result POST reserve is subtracted;
  - an action past that start deadline is dropped, unrun and unreported.

  Batch 2 implements exactly this (`RequestHandler::handleActionReady`). It is checked by the `deadline_counted_from_send_not_arrival` probe case: a 4 000 ms budget with a 1 500 ms server delay is not run, though it would have been under arrival timing.
- **`LedgerAdmission::DUPLICATE` renamed to `ALREADY_SEEN`.**
  - **Why:** a full `<windows.h>` defines `DUPLICATE` as a NetBIOS macro (`nb30.h`), and four plugin sources include `<Windows.h>`. `requests.h` now includes `ActionProtocol.h`, so plugin sources see this enum.
  - **Was it broken?** Those four files include Windows after the project headers, so no current file broke. A file that included Windows first would have.
  - **Found by:** a scratch compile with `<windows.h>` first (`probe/winmacro-check.log`). It failed before the rename and passes after.
- **`implementedCapabilities()` removed** (see "Capabilities" above).
- **The claim refusal allowlist** moved into a shared `refusalCode(body, allowlist)` helper, which the registration and result readers also use. The claim allowlist itself is unchanged.
- **Not changed:** the reviewer's minor points. The 60 001 ms budget edge and the unchecked `dispatch_by` both still fail closed. The probe gaps it listed are not tested in batch 2.
- **Third minor point (a new load drops running entries).** It does not arise in batch 2. The worker runs one item at a time and an action runs synchronously inside its item, so no entry is running when a later item calls `syncLoad`.

## Batch 2

### Adapter interface (`src/features/actions/ActionSource.h`, new, pure)

- **`ActionSource`** is called on the request worker only. It has three methods:
  - `capabilities()`: the catalogue capabilities the adapter really implements.
  - `captureBindings(loadGeneration, wait)`: plain `ActionBinding {rid, plugin, localFormId}` values. It returns an error code instead when the game is no longer in that load. It must leave out an NPC whose provenance cannot be read, never invent one.
  - `execute(ActionCommand, startDeadline)`: returns `ActionExecution {COMPLETED | FAILED | UNKNOWN, code, message}`. It must re-check load, actor and target on the game thread and must not start after the deadline.
- **`ActionCommand`** carries the action ID, load, typed request and both rids, but **no claim token**. The token never leaves the worker.
- **No game dependency.** The header includes only `ActionProtocol.h` and the standard library.
- **Installation:** `RequestHandler::setActions(ActionSource*)`, before `start()`, like `setVoice`. No caller installs one in this batch.

### Request path (`requests.h/.cpp`)

- **Disabled path (no adapter).**
  - `action.ready` is parsed on the receive thread and refused at once: `action_rejected … reason=actions_disabled`. Nothing is queued, and there is no HTTP.
  - `onContextPublished` returns immediately.
  - The plugin installs no `ContextPublisher` listener, so the publisher does not even parse its acknowledgement. The normal path has no extra registration or request.
- **Receive thread** (`onNotification`, `action.ready`):
  - `ActionProtocol::parseReady`, then the adapter check, then the game instance check.
  - The item then goes into the **existing bounded queue (8)**; a full queue drops it with `work_queue_full`.
- **Registration** (`onContextPublished` → `ACTION_REGISTER` → `registerActions`):
  - **When:** only after `ContextPublisher` got a 200 whose `context` echo matches exactly the ready snapshot it sent: instance, client, revision, load and `state: ready`. Never before.
  - **Once per exact context:** at most one attempt per (client, revision), whatever its outcome.
  - **Context checks:** the context must still be the local one before the capture, and again after it.
  - **Body:** `ActionProtocol::buildRegistration` keeps only catalogue capabilities (`action.follow.v1`, `action.look_at.v1`), deduplicated and sorted. It examines at most 64 bindings and keeps at most 32 (the server's limit).
  - **Bindings are dropped one by one, each with a reason:**
    - `invalid_rid`, `player` and `dynamic_reference`;
    - `invalid_plugin` (the server's `CharacterManager::identity` file-name rule);
    - `provenance_mismatch` (12 bits for FE light plugins, else 24);
    - `shared_rid` and `shared_provenance` (every binding sharing it is dropped; none is guessed);
    - `over_limit`.

    So one bad NPC does not cost the whole context its registration. At most 8 drops are named in the log, and the total is counted.
  - **Nothing to register:** with no capability or no binding left, nothing is posted (`action_register_skipped reason=no_capabilities|no_bindings`).
  - **Posting:** one `POST /api/v1/game/actions/register` with exactly the six server keys. The response is accepted only as a 201 `registered` or a 200 `duplicate`, with one stored binding per binding sent. Refusals keep only an allowlisted error code.
  - **Never retried.** A failed or refused registration leaves that context unregistered.
- **Claim** (`handleActionReady`, worker):
  1. `checkReadyContext` against the current snapshot (instance, connected, ready, exact revision and load).
  2. A successful registration for exactly this client, revision and load (`not_registered` otherwise).
  3. `ActionLedger::syncLoad` and `admit` (`ALREADY_SEEN` → `action_duplicate_ignored`, `WRONG_LOAD`, `SATURATED`).
  4. `beginClaim`, and no claim while the worker is stopping.
  5. Read the steady clock, then send the one claim (`HTTP_MAX_TIMEOUT` 3 s).

  A lost (`action_claim_lost`), refused (`action_claim_refused`, allowlisted code) or malformed (`action_claim_invalid`) response is final: the ledger entry is finished, and the action is never retried and never run.
- **After a valid claim** (`runClaimedAction`):
  - **Deadlines:** `resultDeadline = claimSent + resultBudgetMs` and `startDeadline = resultDeadline − 3 000 ms`. `recordClaimed` gets `startDeadline`; its retention of start deadline + 5 s outlasts `resultDeadline`.
  - **The context is checked again:**
    - **Another client or load:** not run and not reported (`action_not_run reason=client_changed|load_changed reported=0`), because the server fences such a result.
    - **Same client and load, but another revision or not ready:** not run. One `failed` result with `CONTEXT_CHANGED` is reported, because the server accepts a claimed action's result across revisions.
    - **Start deadline passed, or worker stopping:** not run and not reported.
  - **Execution:** the adapter's `execute` runs once. An exception is logged and counts as `UNKNOWN`.
- **Result** (`reportActionResult`):
  - **When:** only for `COMPLETED` or `FAILED`. `UNKNOWN` posts nothing, and the server times the action out as `outcome_unknown`.
  - **Body:** `ActionProtocol::buildResultBody`. An outcome the server would refuse (bad code or message) is logged as `action_result_invalid` and not posted.
  - **Posting:** one POST with a timeout of `min(3 s, resultDeadline − now)`, and only if at least 200 ms remain. It is **never retried**.
  - **Acknowledgement:** a 200 with `accepted: true` and `action.action_id` and `action.status` matching. A refusal is logged with an allowlisted code.
- **Logs** carry the action ID, type, rids, load and budget (`ActionProtocol::logFields`). They never carry the claim token, and the result body is never logged. Adapter codes are passed through `escapeControls`.

### Threads, bounds and abort

- **One owner.** All action state (`memberActionLedger`, the registration records) belongs to the request worker. No lock is held across HTTP or the adapter; the queue mutex is the existing one.
- **Thread-safe callers.** `onContextPublished` runs on the publisher thread and only enqueues. `GameContext::snapshot` and `setConnection` are already thread-safe.
- **Worker abort.** `abandonAfterAbort` drops queued action items like any other item. They are only notifications or registration requests, so nothing claimed is lost by it.
- **Exceptions.** An exception between `beginClaim` and `finish` is caught per item by `run()`. It leaves the ledger entry `CLAIMING` or `RUNNING`, which is never reused in that load: this fails closed.
- **Stop time.** `stop()` waits for the item in progress: at most one claim (3 s), the adapter's own bounded execution, and one result POST (3 s).

### Context publisher seam (`context.h/.cpp`)

- **The listener.** `ContextPublisher::setPublishedListener(std::function<void(const ContextSnapshot&)>)` is set before `start()`.
- **When it runs.** After a 200, `notifyPublished` calls it only for a ready snapshot whose `context` echo matches exactly. A mismatch is logged (`context_listener_skipped reason=echo_mismatch`). A listener exception is logged (`context_listener_failed`) and does not make the publish count as failed.
- **Without a listener,** the publisher behaves as before.

### Checks (batch 2)

Evidence: `D:/build/chim4-native-actions/b2/`.

- **Starting state.** `initial-hashes.txt` (90 files) was identical to batch 1's `final-hashes.txt`, and `initial-git-status.txt` was recorded before any edit.
- **Build.** The same configuration as batch 1 (`CHIM_BUILD_PLUGIN=OFF`, cached httplib and nlohmann sources, `FETCHCONTENT_FULLY_DISCONNECTED=ON`), in a new tree `b2/build`.
  - Configure exit 0 (`b2-configure.log`).
  - `chim_transport` and `chim_probe` Release, exit 0, 0 warnings under `/W4 /permissive-` (`b2-build.log`).
  - Rebuilt after the last source edit: exit 0, 0 warnings (`b2-build-final.log`).
- **Scratch probe** `probe/action_probe2.cpp`, outside the repository and not committed. It runs the real `RequestHandler` and `ContextPublisher` from the built `chim_transport.lib` against a loopback `httplib::Server` fake and a fake `ActionSource`. It was built with `probe/build_probe.bat`.

  Final source: **107 passed, 0 failed**, exit 0 (`probe/probe-run.log`, per-scenario logs in `probe/logs/`). It covers:
  - **Registration building:** the exact body; drop reasons for player, dynamic, mismatched, bad plugin, shared rid, shared provenance and zero rid; drops bounded and counted; nothing to register; 32 of 70 bindings kept; response reading (201, duplicate, count mismatch, allowlisted and unknown refusals).
  - **Disabled path:** `actions_disabled`, no register, claim or result request, and the adapter never called.
  - **Registration flow:**
    - posted once after the published seam, with the exact context fields;
    - a second publish of the same context gives `already_attempted`;
    - a context that is no longer current is skipped without a post;
    - a not-ready context is ignored;
    - no capabilities, or a failed capture, means no post;
    - a 404 `character_not_found` is logged and not retried, and a later `action.ready` is `not_registered` with no claim.
  - **Happy path:**
    - one claim on the exact path and with the exact body;
    - the adapter command has the right rids, type, distance and load;
    - start deadline = claim send + budget − 3 000 ms (26 999 ms after the fake received the claim, for a 30 s budget);
    - the exact result body including the token;
    - acknowledged.
  - **Deduplication:** repeats after completion, and two repeats while the first claim was in flight, give exactly one claim and one run.
  - **Claim failures:**
    - **lost:** the fake replied after the client's 3 s timeout;
    - **refused:** 409 `already_claimed`;
    - **malformed:** a record that is not dispatched.

    Each gives one claim attempt, no run and no result, and a repeat notification is ignored.
  - **Stale notifications:** wrong load, old revision, another game instance and a probe ID mismatch give no claims.
  - **Changes between claim and response:**
    - **reconnect:** not run, no result;
    - **new load:** not run, no result;
    - **revision change:** not run, and exactly one `failed CONTEXT_CHANGED`.
  - **Deadline:**
    - a 4 000 ms budget with a 1 500 ms server delay is **not run**, so the deadline counts from the send, not from arrival;
    - the control without delay runs, with 977 ms of start window left;
    - a 2 500 ms budget (less than the reserve) is not run.
  - **Outcomes:**
    - `UNKNOWN` and an adapter exception: no result;
    - `FAILED`: the exact error envelope;
    - an invalid code: not posted;
    - a 409 `result_fenced`, and a result POST that timed out: one attempt each, not retried.
  - **Flood:** 20 notifications give `work_queue_full`, at most 9 claims, and each claim runs once.
  - **Publisher:** the listener is called once with the exact ready snapshot; not called on an echo mismatch or for a not-ready context; without a listener, publishing is unchanged and nothing else happens.
  - **Logs:** the claim token appears in none of the probe logs.
- **First run** (`probe/probe-run1-failed.log`): 106/1. The one failure was a probe expectation: it forgot that the `bogus.cap` capability is also counted as a drop. No product code changed between that run and the passing one, apart from the later `ALREADY_SEEN` rename. The rename was followed by a rebuild and a full rerun.
- **Batch 1 regression** (`probe/b1-regression/`): the batch 1 probe was copied with only the rename and the removed `implementedCapabilities()` check adapted (`probe/b1-regression/regression.diff`: 3 changed lines). Against the final library: **97 passed, 0 failed**.
- **Windows macro check** (`probe/winmacro_check.cpp`, `winmacro-check.log`): `requests.h` and `ActionSource.h` after a full `<windows.h>`, `/W4 /permissive-`. It failed on `DUPLICATE` before the rename and compiles cleanly after it.
- **Format.**
  - No tabs and no trailing spaces in any changed source.
  - Line endings kept: CRLF in `requests.cpp`, `requests.h`, `context.cpp` and `context.h`; LF in the `features/actions` files, `CMakeLists.txt` and this doc.
  - `context.cpp` was briefly turned into LF by a `sed` edit. CRLF was restored, and rebuilding the pre-edit text from the restored file reproduced its initial SHA-256 exactly.
- **Source hashes:** `final-hashes.txt`, `changed-files.txt` and `final-git-status.txt`.

### Changed files (batch 2)

- **New:** `src/features/actions/ActionSource.h`.
- **Changed:**
  - `src/features/actions/ActionProtocol.h/.cpp`: the batch 1 corrections and the registration and result readers.
  - `src/requests.h/.cpp` and `src/context.h/.cpp`.
  - `docs/s38-native-actions.md`.
  - `CMakeLists.txt`: the `ActionSource.h` header added to the existing actions source line, and its comment. The file's tabs are kept (a known gap, §3.1).
- **Not changed:** `plugin.cpp`, `cli.cpp`, the UI, MiniHUD, INI and config files, and every other inherited file.

### Coding standards check (batch 2)

- **Rules checked:** the C++ section and general principles of `coding_standards.txt`, plus the AGENTS checklist.
- **Purpose comments.** `ActionSource.h` has one, and the purpose comments of `requests.h/.cpp`, `ActionProtocol.h/.cpp` and `CMakeLists.txt` were updated.
- **Method comments.** Every new method and helper has at least one comment line, and the complex ones have two or more: `registerActions`, `handleActionReady`, `runClaimedAction`, `reportActionResult`, `buildRegistration`, `notifyPublished` and `bindingRefusal`.
- **Naming and format.** PascalCase types, camelCase methods and members (`member`/`arg` prefixes kept), UPPER_SNAKE_CASE constants and enumerators, four spaces and same-line braces. The `switch` style follows each file.
- **Ownership.**
  - The wire format and binding rules live in `ActionProtocol`, which is pure.
  - Orchestration lives in `RequestHandler`, on the existing worker and queue.
  - The game work belongs to the `ActionSource` interface; no game code is in this batch.
  - The publisher only signals.
- **Threads.** No new lock and no lock across I/O. Worker-only state is documented in the header. The listener and the adapter are set before `start()`.
- **Error handling.**
  - Every refusal and drop is logged with a named reason.
  - Lost or unknown outcomes are never retried or invented.
  - Adapter exceptions are caught and treated as unknown.
- **Secrets.** The claim token reaches no log line, and the adapter never sees it.
- **Wording.** None of the discouraged jargon terms appear in new comments.
- **Justified exceptions and remaining gaps:**
  - `CMakeLists.txt` keeps its tabs (§3.1).
  - Some new lines are 150–165 characters long. The standard sets no line length, and nearby existing lines are as long.
  - `validPluginName` and the rid rules partly repeat server rules on purpose. Each binding is checked on its own, so the server's all-or-nothing registration is not lost to one bad NPC.
- **Baseline review.** `docs/coding-standards-review.md` was consulted. No finding was resolved or affected by this batch, so it is unchanged.
- **This is not compliance by build.** The checks are the reading above plus the probe, the regression probe and the macro checks.

### Limits (batch 2)

- **Not exercised:**
  - the plugin build (`CHIM_BUILD_PLUGIN=OFF`): plugin sources now see `ActionProtocol.h` through `requests.h`, and that was only checked by the `<windows.h>` scratch compile;
  - the real ChimServer, PostgreSQL and the relay (WebSocket delivery of `action.ready`). All server responses were hand-built in the fake, following `MessageManager` as read;
  - any game thread, Skyrim, `chim_probe` flows and concurrency beyond the scripted cases.
- **Registration is all-or-nothing on the server.** A binding whose character the server has never registered gives a 404 `character_not_found` for the whole registration. That context then stays unregistered (logged, not retried), and the next accepted context tries again. The client cannot see this before posting. The batch 3 adapter should therefore offer only NPCs whose identity the server has confirmed in this process, for example through acknowledged snapshots.
- **One attempt per context.** A transient failure (transport error or 502/503/504) also leaves that context unregistered until the next context revision.
- **Shared queue.** Action items share the request worker's 8-item queue with dialogue and location work, so a burst of one kind can drop the other (logged).
- **A full ledger.** A `CLAIMING` or `RUNNING` entry left by an exception is never reused in that load. Repeated failures can saturate the ledger, which then refuses new actions.
- **Context-changed report.** A claimed action whose revision moved before it started is reported `failed CONTEXT_CHANGED`. That is a true "not run". The server records it as the client's report.
- **Review outcome.** The independent batch 2 review accepted batch 2 and the batch 1 correction (`b2-review/opus.json`). Batch 3a changes three of the limits above: registration now retries once (M5), action work has its own queue lane (M3), and the ledger entry is finished by a guard (L3). Nothing has been deployed, committed or run in game.

## Batch 3a

Safeguards the batch 2 review required before any adapter is installed. No adapter is installed: `plugin.cpp`, `cli.cpp` and the context publisher wiring are unchanged.

### What changed

- **M1. The adapter gets everything it must re-check** (`ActionSource.h`, `ActionCommand`).
  - The command now carries `clientId`, `contextRevision` and `loadGeneration`: the context the claim was sent and accepted in.
  - `actorRid`/`targetRid` are replaced by `actor` and `target`, each an `ActionBinding {rid, plugin, localFormId}`. These are copied from the bindings the server confirmed at registration (M2), not from the claim alone.
  - The `execute` contract now says what the game-thread task must re-check before acting: the stop flag, the client, revision and load, and that both rids resolve to loaded actors with exactly that plugin and plugin-local form ID. A failed re-check is `FAILED` with a code. Batch 3b implements that re-check; this batch only supplies the values.
- **M2. Registration bindings are read and kept** (`ActionProtocol::parseRegistrationResponse`, `matchClaimBindings`).
  - `Registration` now keeps the bindings it put in the body (`bindings`, replacing `bindingCount`).
  - The response's `bindings` must be exactly `{character_id, rid}` per entry (the server's `registerActionCapabilities` result), with one entry per sent binding.
  - Each rid must be one of the sent rids, as exact text, and appear once. Each `character_id` must be an integer from 1 to 2^53−1 and must be distinct.
  - Refusal reasons: `malformed_response`, `malformed_binding`, `unknown_binding_rid`, `repeated_binding_rid` and `shared_character_id`. A refused response leaves the context unregistered, so no action is claimed in it.
  - An accepted registration stores the `RegisteredBinding {characterId, binding}` list with the registered context (`RegisteredContext::bindings`).
  - **Claim check.** After the context and deadline checks, `runClaimedAction` requires the claimed actor and target character IDs to be registered, each to exactly the claimed rid. On a mismatch the action is not run and one `failed BINDING_MISMATCH` is reported (`action_not_run reason=actor_binding_mismatch|target_binding_mismatch report=attempt`). That is a known "not run" outcome.
- **M3. Action work is bounded and goes after other work** (`RequestHandler::enqueue`, `run`).
  - Query and dialogue items keep their own 8 slots, and action items no longer count against them.
  - At most **one `action.ready`** waits in the queue. Another one is dropped before any claim (`action_rejected reason=action_slot_busy`), so it is never claimed and the server ends it at its own deadline.
  - At most **one registration** waits. A newer one replaces the queued one, which could only have been skipped as stale (`action_register_superseded`).
  - The worker always takes the oldest query or dialogue item first, and action work only when none is waiting. No new thread or framework was added.
  - **Longest uninterruptible blocking, written next to the constants in `requests.cpp`:**
    - an `action.ready` item: one claim (3 s), one execution (`ACTION_EXECUTE_WAIT` 2 s plus the adapter's game-task grace, 1 s in the plugin) and one result post (3 s), about **9 s**;
    - a registration item: two captures (2 s plus grace each), two posts (3 s each) and one 250 ms backoff, about **12.3 s**.

    Query or dialogue work queued during that time runs next, before any other action work.
  - **Cancellation is unchanged:** `dialogue.cancel` and `phase=failed` are still applied at once on the receive thread.
- **M4. Execution has a bounded wait and a stop flag** (`ActionSource::execute`).
  - The signature is now `execute(command, startDeadline, wait, stop)`, following the existing `capture(..., argWait)` and `GameTaskDispatcher` conventions.
  - `wait` is `min(ACTION_EXECUTE_WAIT, startDeadline − now)`, at least 1 ms, so the worker never waits past the start deadline. The adapter returns within `wait` plus the dispatcher's grace, with `UNKNOWN` when a started task has not finished.
  - `stop` is an `ActionStopFlag` (`std::shared_ptr<const std::atomic<bool>>`). `start()` makes a fresh flag, and `stop()` or a worker abort sets it. Because it is shared, a queued game-thread task may keep a copy and read it after the worker has gone. It is a value, not a callback, so no caller code runs on another thread.
  - The contract requires at most one game-thread task, no thread of the adapter's own and no callbacks on other threads.
  - `action_executed` and `action_outcome_unknown` now log `wait_ms` and `execute_ms`, so an adapter that overruns its bound shows up in the log.
- **M5. Server-known NPCs only, and one bounded registration retry** (`ActionSource::captureBindings` contract, `registerActions`).
  - The contract now says the adapter offers only NPCs whose exact provenance the server already knows as characters, never an unknown NPC or a guess. The worker cannot check this itself; batch 3b must supply such a list.
  - **Capture:** a capture that fails with `CAPTURE_TIMEOUT` is tried once more (`action_register_capture_retry`), but only while the context is still current and the worker is not stopping. Any other capture error is final.
  - **Post:** a transport failure or a 5xx is posted once more (`action_register_retry`), with the **same serialized bytes**, after the 250 ms backoff, and only while the context is still current and the worker is not stopping. The server answers an identical repeat as a duplicate. Any 4xx (for example `character_not_found`) and any malformed 2xx are final.
  - So at most 2 captures and 2 posts per context. There is no polling and no timer, and claims and results are still never retried.
- **M6. Lifetime rule for the wiring (no code yet).** The `ActionSource` and `setActions` comments now say that the adapter must outlive `RequestHandler::stop()`, and that the context publisher must be stopped before the request handler is destroyed. Batch 3b's wiring must follow this.
- **L1. Honest logging.** The context-changed path logs `report=attempt` instead of `reported=1`, and `reportActionResult` then logs what actually happened. `action_outcome_unknown` now says `reported=0`.
- **L2. Client and load are re-checked before any result post** (`reportActionResult`). If either changed, nothing is posted (`action_result_skipped reason=client_changed|load_changed reported=0`), because the server fences such a result.
- **L3. Ledger guard.** After `beginClaim`, a scope guard (`LedgerFinish` in `requests.cpp`) finishes the entry on every exit, an exception included. Finishing only stops the ID from being claimed again in this load. It does not undo anything the action did, and nothing claims it did.
- **L4. `recordClaimed` is honoured.** If it fails, the action is not run (`action_not_run reason=ledger_state reported=0`), and the server times it out.

### Checks (batch 3a)

Evidence: `D:/build/chim4-native-actions/b3a/`.

- **Starting state.** `initial-hashes.txt` (91 files) was identical, line for line, to batch 2's `final-hashes.txt`. `initial-git-status.txt` was recorded before any edit.
- **Build.** The batch 2 configuration (`CHIM_BUILD_PLUGIN=OFF`, cached httplib and nlohmann sources, `FETCHCONTENT_FULLY_DISCONNECTED=ON`, Visual Studio 17 2022 x64) in a new tree, `b3a/build`.
  - Configure exit 0 (`b3a-configure.log`).
  - `chim_transport` and `chim_probe` Release: exit 0, 0 warnings (`b3a-build.log`).
  - Rebuilt after the last source edit (`b3a-build-final.log`).
- **Scratch probe** `probe/action_probe3.cpp`, outside the repository. It is the batch 2 probe extended narrowly (`scratch/make_probe3.py`, `scratch/fix_dedup.py`), built with `probe/build_probe.bat`. The fake server now answers registration with the server's `{character_id, rid}` mapping and has modes for 503, a dropped response, an unknown rid, a shared character ID, a swapped claim and a `GET /api/v1/requests/{id}` order log.
  - **Final run: 165 passed, 0 failed**, exit 0 (`probe/probe-run.log`, scenario logs in `probe/logs/`).
  - Batch 2 had 107 checks. Five were replaced by stricter versions: `register_response_201`, `register_capture_failure_no_post`, `dedup_inflight_two_ignored`, `flood_queue_full_logged` and `flood_bounded`. 63 checks are new.
  - **First run** (`probe/probe-run1-failed.log`): 164/1. The failure was `dedup_inflight_two_ignored`. With one action slot, the third of three quick copies of the same notification is now dropped at the queue instead of by the ledger. The expectation was updated to one `action_duplicate_ignored` plus one `action_slot_busy`, with still exactly one claim and one run. No product code changed between the two runs.
  - **What the new checks cover:**
    - **M1:** the command carries the client, revision, load, character IDs and the registered plugin and local IDs.
    - **M2:**
      - the exact mapping is accepted, in the server's character-ID order;
      - refused: a count mismatch, an unknown rid, a repeated rid, a shared character ID, a lowercase rid, extra keys, and a string, zero or float character ID;
      - bindings are filled only when accepted;
      - claim matching: a match, swapped rids, an unknown character and an empty registration;
      - end to end: a swapped claim is not run and gives one `failed BINDING_MISMATCH`; an unknown-rid or shared-character response is refused, and a later `action.ready` is `not_registered` with no claim.
    - **M3:**
      - a running action plus 8 queued queries and one pending action: the 9th query gives `work_queue_full`, and a second pending action gives `action_slot_busy`;
      - the fake server saw `claim:act_a`, then `request:req_0` to `req_7`, then `claim:act_b`;
      - a flood of 20 gives 2 claims and 18 `action_slot_busy`, and no `work_queue_full`;
      - a newer registration replaces a queued one, and only the newest is processed.
    - **M4:**
      - `wait_ms` is 2 000 with a 30 s budget, and 999 ms (equal to the start window) with a 4 s budget;
      - the stop flag is given and clear while running, is set after `stop()`, and is still readable after the handler is destroyed.
    - **M5:**
      - a 503 then 201, and a dropped response then 201: two posts with byte-identical bodies, then registered;
      - two 503s: exactly two posts, `action_register_failed`, then `not_registered`;
      - a context that moved during the 503: one post, no retry;
      - a 404: one post, no retry;
      - one `CAPTURE_TIMEOUT`: two captures, then registered;
      - two timeouts: two captures and no post;
      - `LOAD_CHANGED`: one capture only.
    - **L1:** the context-changed path logs `report=attempt`, then `action_result_posted`, and never `reported=1`.
    - **L2:** a reconnect or a new load during execution gives `action_result_skipped … reported=0` and no result post.
- **Batch 1 regression** (`probe/b1-regression/`): the batch 2 copy of the batch 1 probe, unchanged, rebuilt against the batch 3a library: **97 passed, 0 failed**.
- **Windows macro check** (`probe/winmacro_check.cpp`, `winmacro-check.log`): `requests.h` and `ActionSource.h` after a full `<windows.h>`, `/W4 /permissive-`: compiles, exit 0.
- **Format.** No tabs and no trailing spaces in the changed files. Line endings are kept: CRLF in `requests.cpp` and `requests.h`; LF in the `features/actions` files and this doc (checked byte by byte and with `git ls-files --eol`).
- **Source hashes:** `final-hashes.txt`, `changed-files.txt` and `final-git-status.txt`.
- **Not checked by a test, only by reading the code:**
  - the L3 guard after an exception, which `RequestHandler` gives a probe no way to cause after `beginClaim`;
  - the L4 refusal, which cannot happen on one worker thread;
  - the 9 s and 12.3 s bounds, which are worked out from the constants and the plugin's 1 s `TASK_GRACE`, not measured.

### Changed files (batch 3a)

- `src/features/actions/ActionProtocol.h/.cpp`: `RegisteredBinding`, `Registration::bindings`, the binding-aware `parseRegistrationResponse` and `matchClaimBindings`.
- `src/features/actions/ActionSource.h`: the `ActionCommand` context and provenance fields, `ActionStopFlag`, the bounded `execute` signature, and the binding, stop and lifetime rules.
- `src/requests.h/.cpp`: the queue lanes and priority, the registration retry and kept bindings, the ledger guard, the `recordClaimed` check, the binding match, the bounded execute call and the result re-check.
- `docs/s38-native-actions.md`.
- **Not changed:** `plugin.cpp`, `cli.cpp`, `context.h/.cpp`, `CMakeLists.txt`, the UI, INI and config files, `docs/coding-standards-review.md`, and every other inherited file. The server worktree was only read.

### Coding standards check (batch 3a)

- **Rules checked:** the C++ section and general principles of `coding_standards.txt`, and the AGENTS checklist.
- **Purpose comments.** Every changed file's purpose comment still describes it.
- **Method comments.** Each new or changed method and helper has a comment. The longer ones have two or more lines: `parseRegistrationResponse`, `matchClaimBindings`, `enqueue`, `registerActions`, `runClaimedAction`, `reportActionResult`, `LedgerFinish` and `execute`.
- **Naming and format.** PascalCase types, camelCase methods and members (the `member`/`arg` prefixes are kept), UPPER_SNAKE_CASE constants, four spaces and same-line braces.
- **Ownership.**
  - The binding rules are pure functions in `ActionProtocol`.
  - The registered mapping, the ledger and the queue rules belong to the request worker, which owns them.
  - Game work stays behind `ActionSource`.
- **Threads and resources.**
  - No new thread and no new lock. The queue lanes use the existing queue mutex, and no lock is held across I/O.
  - The stop flag is a shared atomic, so a game task cannot outlive the memory it reads.
  - The ledger guard is RAII and does not throw from its destructor.
- **Error handling.**
  - Every new refusal is logged with a named reason.
  - Retries are bounded, use the same bytes, and happen only while the context is still current.
  - Unknown outcomes are still never reported or retried.
- **Secrets.** The claim token is still in no log line.
- **Justified exceptions and remaining gaps:**
  - Some lines are still 150–170 characters long; the standard sets no limit.
  - `LedgerFinish` is a small class in `requests.cpp`'s anonymous namespace, not its own file. It has one user.
  - `RESULT_POST_BACKOFF` is reused as the registration retry pause, rather than adding a near-identical constant.
- **Baseline review.** `docs/coding-standards-review.md` was consulted. No finding was resolved or affected by this batch, so it is unchanged.
- **This is not compliance by build.** The checks are the reading above plus the probe, the regression probe and the macro check.

### Limits and next steps (batch 3a)

- **Not exercised:** the plugin build (`CHIM_BUILD_PLUGIN=OFF`), the real ChimServer and relay, any game thread and Skyrim. All server answers are hand-built in the fake, following `MessageManager` and `DBManager::registerActionCapabilities` as read.
- **The game-thread re-check (M1, M4) is a written rule only** until batch 3b implements the adapter. The worker supplies the values and bounds; it cannot see what the game task checks.
- **Server-known NPCs (M5).** The worker cannot tell which NPCs the server knows. Batch 3b needs a source for that. The proposed small follow-up is to offer only NPCs whose snapshot the server has acknowledged in this process. A per-binding skip on the server would be a server change and is out of scope here.
- **M6 wiring order** applies when 3b installs the adapter: stop the context publisher first, then the request handler, and keep the adapter alive until both have stopped.
- **A dropped `action.ready`** (slot busy) is never claimed, and the server ends it at its own deadline. Under continuous query or dialogue work, a pending action may wait until its start deadline passes, and is then not run and not reported.
- **Independent review of batch 3a is pending.** Nothing has been deployed, committed or run in game.

## Batch 4 offline integration (22 October 2026, independently accepted by Opus 5.5)

Evidence: `D:/build/chim4-native-actions/b4/RESULTS.md` and `b4/out/run2/`. No product source changed. The compiled b3b-fix `chim_probe.exe` (SHA-256 `58108B5A…D2877F`, unchanged) ran with `--ready-context --simulate-actions` against a disposable stack:
- a real ChimServer `app-router`, `NotifyServer`, dialogue worker and action worker;
- a migrated PostgreSQL 15 cluster with a limited role;
- a fake LLM and a fake TTS.

**Final run: 30/30.** Run1 was 29/1; the one failure was a fixture key-order check, fixed in the fixture.

**Covered:**
- registration, manual `chim:follow` and `chim:look_at`, and an AI-proposed follow released after a confirmed `spoken` receipt;
- all of these completed as SIMULATED, with one claim and one result each, matching DB rows and the S37 result body;
- a GET authorizes nothing;
- a duplicate `action.ready` gives one claim;
- a lost claim response is not run and not retried, then ends `outcome_unknown`;
- deadline expiry: a budget under the reserve is not run, and a late claim is refused as expired;
- a reconnect fences the old-revision notification.

**Simulated (labelled):** the player request, the capture and the speech receipt are posted by the scratch driver. Its proxy diverts the probe's `dialogue.turn` notifications. Execution is the probe's simulation.

**Not covered:** a missing or mismatched target (no honest external injection; shared-bridge 85-check probe only), a load-generation change, and in-flight races (165-check probe). Nothing was deployed, run in game or committed.

### Final evidence corrections

The independent integration review accepted the result with no blockers. The two result_timeout rows had already timed out before the action-worker pass; that pass ended the old-context unclaimed row. The fixture does not prove which earlier sweep ended the claimed rows. Reconnect during a still-running claim is not covered here. The dialogue proxy deliberately diverted the reply notification and caused relay_outcome_unknown; the scripted speech receipt still drove the action release. This verifies the action path, not native speech delivery. The observed lost-claim read timeout was about 2 seconds, under the overall 3-second cap. See b4/RESULTS.md for the corrected detailed record.
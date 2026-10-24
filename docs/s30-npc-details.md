# S30b — Read-only NPC Details (client)

Status: implemented and checked offline (native probe with mock HTTP, real headless Chrome with a mock bridge, x64
Release build). Not run inside Skyrim or PrismaUI, and not run against the live ChimServer route.

The wire format is S30a's `POST /api/v1/game/character/details` (`D:/build/chim4-s30/CONTRACT.md`). No new fields were
invented and no server change is requested.

## What the player sees

The Master Menu has a third button, **NPC Details**, styled like the other 3.0 dark/orange compact buttons. It opens a
subpage with:

- Identity: the server's last-seen display name (falling back to the in-game name captured at opening) and the
  reference provenance `plugin · local form ID`, so two NPCs with the same name can be told apart.
- Saved roleplay: short description, occupation, race, gender, appearance, personality, speech style, background,
  goals (in stored order, with status) and Custom. Blank values are kept blank and shown with a grey *Not set*
  placeholder; Custom is never filled with preset text. Fields the server shortened are marked *(shortened)* and a
  note is shown.
- Saved settings: the assigned settings preset (label or `Preset N`, *(archived)* when archived, *Not set* when none)
  and the voice status in words, with the stored engine and voice ID when present.
- A note that these are the server's saved values and may differ from what is active in game.

Nothing can be edited, activated or previewed; memories and new settings are not shown.

Target states shown without any request: no person under the crosshair, person too far or not loaded, a dynamic (FF)
reference, an unidentifiable reference. Request states: requesting (the page's command is waiting for native),
loading (native has a request in flight), ready, unavailable (with route-missing and no-worker wording), stale,
offline, unknown (the server has no character for this reference). Errors offer **Try again**, except
`route_missing` and `no_worker`, where a retry cannot succeed; nothing retries automatically. **Back** and **Close** are
usable in every state, including loading.

## Flow and fences

1. Menu key → `MasterMenu::openMenu()` (game thread). Before `Show`/`Focus` hides the crosshair,
   `captureTarget()` reads `CrosshairPickData`, checks the actor (not the player, loaded, within reach, not FF) and its
   provenance with `ActorTargeting::referenceProvenance()`. The target is stored in `memberNpc.target` and never
   changes for the session; looking elsewhere later does not retarget.
2. The page sends `{"action":"npc_details","session":N}` only when the subpage opens or Try again is pressed. The page
   never supplies a target, name, URL or character ID.
3. `requestDetails()` (game thread) re-checks context revision, readiness and load generation (a change closes the
   menu), cancels the previous request of the session, assigns a new request generation (global, never reset) and
   submits `{game_instance_id, client_id, context_revision, load_generation, target{rid, plugin, local_form_id}}` to
   the worker. No connection → `offline`; no worker → `unavailable/no_worker`.
4. `NpcDetailsWorker` (one thread, one waiting slot, one request in flight, no per-click threads) posts through
   `makeApiClient()` (configured app host/port, 2 s connect, 2 s I/O, 4 s total, no keep-alive, no redirects, no proxy)
   with the response cap raised to 64 KiB. No `Origin` header is sent. A newer submit replaces a waiting one; a
   result is kept only if its request was neither cancelled nor superseded. The request is moved out of its slot,
   and building the body, the exchange and reading the answer share one catch-all that ends as
   `unavailable/client_error`; the result log line is best effort and a throwing notifier is logged without ending the
   worker. If the worker loop still ends with an exception (in practice a mutex or condition variable failure), the
   thread entry catches it and `abandonAfterAbort()` marks the worker stopped (later submits return false, shown as
   `unavailable/not_submitted`), drops the waiting request and delivers `unavailable/client_error` for the newest
   request that was waiting or in flight, unless that generation was cancelled or `stop()` already ran.
5. `NpcDetailsMessages::readResponse()` checks the schema, that `context` echoes the instance, client, context
   revision and load generation exactly (otherwise `stale`), that `character.plugin_name`/`local_form_id` equal the
   request (case-insensitive plugin; otherwise `identity_mismatch`), and every field's type, enum and byte cap
   (otherwise `invalid_response`). nlohmann rejects invalid UTF-8. 404/405 without `character_not_found` →
   `unavailable/route_missing` (older server), 409 stale/no/not-ready context → `stale`, 404 `character_not_found` →
   `unknown`, unreachable/timeout → `offline`.
6. The worker only calls the notifier, which queues one game-thread task (`memberDetailsQueued`). If `AddTask` throws
   or the interface is missing, `memberDetailsOwed` is set and the plugin's existing recovery step
   (`applyDeferredRender()`) applies it later, as for the menu's other owed work.
7. `applyDetailsResult()` (game thread) shows a result only for an open session, in state `loading`, with the same
   request generation, while `GameContext::isCurrent(menu context revision)` and the same load generation hold.

Close, load, reconnect and session change close the menu (existing context check), which cancels the request and
clears the page state. Back is local navigation only: it hides the result and sends no command, so native neither
cancels nor aborts the request. The exchange runs to its own bounded end (4 s at most) and native still applies its
answer to its own state, but the page does not show it because the subpage is closed. Reopening the subpage cancels
it natively (a new request replaces it), and Close cancels it as above. The page only shows an answer whose
generation is newer than the one seen when the subpage was opened, so reopening never flashes older details. Back,
Close and Escape stay enabled during a fetch; the request's own guard (2.5 s) is separate from the native command
guard.

## Trust

The server requires a loopback peer and no `Origin`. That is local-process trust only; there is no remote
authentication and this client does not claim one. The browser view has no network access to the server.

## Files

- `src/features/npc/NpcDetails.h/.cpp` (new, `chim_transport`): target/state/DTO types, request builder, response
  validator, page JSON, worker.
- `src/features/menu/MasterMenu.h/.cpp`: target capture, `npc_details` command, result application, cancellation.
- `src/features/menu/MenuMessages.h/.cpp`: `NPC_DETAILS` action and the `npc` snapshot member.
- `src/json_http.h`: declaration of `npcPageJson()`.
- `src/plugin.cpp`: creates the process-lifetime worker next to the chat worker.
- `CMakeLists.txt`: adds the new sources to `chim_transport`.
- `Data/PrismaUI/views/CHIM4/menu.html/.js/.css`: button, subpage, validation, rendering with `textContent` only.

## Limits

- Not verified in Skyrim/PrismaUI: crosshair capture before focus, Prisma focus/hide lifecycle, and real game-thread
  timing are untested.
- Not run against the live server route; the native tests use a fixture that follows the contract.
- An HTTP exchange in flight is not aborted on Back or Close. Close cancels it, so its result is dropped; Back does
  not cancel it, and the page ignores the answer. Either way the exchange is bounded by the 4 s timeout.
- Worker abort recovery is best effort, not a no-terminate guarantee. If the worker mutex itself fails, recovery
  cannot run (`npc_details_recovery_error stage=take`). The page then stays on loading until the menu closes; Back
  and Close still work, but later calls into the worker can fail or block on the same mutex. In MSVC Debug builds a
  noexcept `std::string` move allocates and calls `std::terminate` if that allocation fails. In the Release build an
  allocation failure ends that request as `client_error` and can lose log lines, but it does not end the worker.
  This was checked offline with injected failures, not in game.
- The page drops a snapshot over 131072 characters (`MAX_RENDER_JSON` in `menu.js`). Native does not enforce that
  limit. With every NPC Details and recent-conversation cap filled, including quote-heavy text, a scratch probe
  measured a 126070-byte snapshot.
- `display_name` from the server is shown only as a name; identity is plugin plus local form ID.

# S33 — Prisma Status Bar

A small, non-interactive PrismaUI overlay in the top-right corner. It shows the
server connection and the state of the open CHIM chat. The look follows the CHIM
3.0 status HUD (`AIAgent/PrismaUI/views/CHIM/status_hud.*` at `fc56996`). Only the
presentation was reused: none of 3.0's polling, backend or Papyrus code was.

## What it shows

| Shown | Source (existing 4.0 state) |
|---|---|
| Online / Offline | `GameContext`: ready and a server client id |
| No chat | no chat panel session is open |
| Chat ready + person | an open session in `idle`; the name comes from the panel's bound target, not from the crosshair |
| Sending | `sending` before the server accepts the turn |
| Awaiting reply | `sending` after acceptance (`activeRevision != 0`) |
| Preparing voice | a voiced reply was presented and its voice turn is pending |
| Speaking | only after `ChatPanel::voiceStarted()` for that owned voice turn |
| Cancelling / Cancelled / Request failed | the panel's `cancelling`, `cancelled` and `error` statuses |

3.0's mode, model and focus badges are left out because 4.0 has no data for them.

## Behaviour checklist

- [x] Off by default. The **Status Bar: On/Off** button in the Master Menu switches it. The setting lasts for the game process only; it is not saved and there is no new hotkey.
- [x] If PrismaUI is missing, the view could not be created, or its page has not loaded, the menu shows **Status Bar: Unavailable** with the button disabled. It never shows "On" in that case.
- [x] It is hidden and its text cleared while the Main Menu, a loading screen or a blocking menu is open (the same list the chat panel uses). It is also hidden before a game is loaded. An opening blocking menu hides it immediately.
- [x] Blocking menus are tracked from their own open and close events (`BlockingMenuSet`, one bit per listed menu), so a render queued before a menu opened cannot show the bar under it. With overlapping menus the bar stays hidden until the close event of the last one. `GameState::blockingMenuOpen()` is still checked, but it can only add hiding (menus that opened before the status bar heard of them, or a missing UI).
- [x] It never calls `Focus`, has no JS listener, uses `pointer-events: none` and has no focusable elements.
- [x] Updates are driven by events only. Every chat state change already ends in `ChatPanel::render()`, which now passes a small `ChatActivity` copy to the status bar after releasing its lock. Context and connection changes arrive through the existing `GameContext` listener, and menu changes through the existing `MenuSink`. The status bar is told after the chat page received its own snapshot. Pending updates are merged into one queued SKSE task, and snapshots that did not change are dropped. There is no timer, worker, polling or HTTP.
- [x] Engine and Prisma calls run on the game thread only. The context listener only sets an atomic flag and queues a task. No mutex is held across a Prisma call or callback.
- [x] Stale state clears. A reload, new game or new connection closes the chat through the existing context check, and that close renders "No chat" with no person. Cancel, error, chat close and voice end each clear the speaking flag.
- [x] The status bar does not rely on that check running first. Each `ChatActivity` carries the context revision and load generation its session was opened in. `StatusModel::derive()` shows a session only when both match the current context and the context is connected and ready; otherwise it shows "No chat" with no person and no speaking.
- [x] The person's name is capped at 96 bytes (cut on a UTF-8 boundary) in native code and 40 code points in the page. It is serialized with `dumpJson` and shown with `textContent` only.
- [x] Recovery is covered: a render or DOM-ready that could not be queued (including a missing SKSE task interface for renders) is owed and applied by `GameEvents::applyDeferredWork()`. The owed render is one flag, so repeated failures stay bounded.
- [x] A failing status render cannot leave the status bar or reach the game or the chat panel. `StatusBar::render()` records a snapshot as sent only after the page call and Show/Hide succeeded (`changed()`, `takeRevision()`, `commit()`). On any exception it forgets the last snapshot, owes a new render, hides the view when Prisma still answers, and logs `status_render_failed` through `Log::writeFailure`. A used revision is never reused, so the page does not drop the retry.
- [x] The status bar is optional for the chat panel. `ChatPanel::render()` copies the activity in its own guarded block (a failure clears it and logs `status_activity_failed`), sends the chat page first, then hands the activity over by move (`onChatActivity` is `noexcept`). A failure of the chat page's own snapshot still leaves `render()` as before, after the status bar was told.

## Files

- `src/features/status/StatusModel.{h,cpp}`: portable state rules, JSON and duplicate check (in `chim_transport`)
- `src/features/status/StatusBar.{h,cpp}`: the view, the on/off setting and event-driven rendering (in `chim`)
- `Data/PrismaUI/views/CHIM4/status.{html,css,js}`: the overlay page
- Hooks in `ChatPanel`, `GameEvents`, `MasterMenu`, `MenuMessages`, `plugin.cpp` and `CMakeLists.txt`
- The Master Menu page (`menu.html`, `menu.js`) gains the Status Bar button

## Lifecycle correction checks (2026-10-20)

Scratch work in `D:/build/chim4-s33/fix` (not committed); the files before the correction are in `D:/build/chim4-s33/fix-before`.

- Portable: the existing status probe still passes 61 of 61 checks. A new scratch probe (`fix_probe.cpp`) passes 29 of 29 checks. It covers older and newer context revisions, a load-generation mismatch, disconnected and unfenced activity, failure then recovery through a throwing stand-in that follows `render()`'s order, overlapping, repeated and stray menu events, and out-of-range menu indexes.
- Browser: the S33 status page driver passes 45 of 45 checks (the page was not changed by this correction).
- Build: Release `chim` and `chim_probe` build without errors or warnings.
- Source only (not executed): the `noexcept`/catch structure of `StatusBar`, the missing-task-interface path, the order of the chat page and status bar calls in `ChatPanel::render()`, and the `static_assert`s on `ChatActivity`'s non-throwing move and on the size of the menu set.

## Limits (not proven)

- Not tested in game. No engine proof was gathered for Prisma z-order with the chat or menu views, for input passthrough in the real Ultralight overlay, or for how `IsMenuOpen` times blocking menus.
- `ChatPanel`'s new speaking flag is checked by review and by the offline model probe, not by an engine test.
- The failure paths were exercised only through the portable stand-in, not with a real Prisma or allocation failure. The process may still be unable to recover from a broken heap; the code only ensures the status bar does not add an exception of its own.
- If the game ever skipped the close event of a listed blocking menu, the bar would stay hidden until that menu's next close event. This was not observed and is not tested in game.
- A render that keeps failing logs `status_render_failed` on each retry. Retries happen only on existing game events, so they are bounded by those events, but the log line is not rate-limited.
- If the chat panel's own page never loads, its renders still update the status bar. A chat cannot open in that state, though.
- On short screens (1024×480) the sixth main-menu button sits inside the menu's existing scroll area.
- This stage does not include a MiniHUD, Actions, Diaries or edit controls.

## Final independent review (2026-10-20)

Review `afe0b175-7302-48b4-9e8b-2282cb818769`: PASS, no blockers. Its two nits were corrected in `StatusModel.h` with comment and whitespace changes only: the `BlockingMenuSet::update` comment now describes only the `false` return (the caller's bounds check and the `static_assert` on `CAPACITY` keep that case unreachable), and the fields of `ChatActivity` and `StatusInputs` are aligned consistently. No signatures, values or logic changed.

Current labels, kept on purpose:

- **Chat ready** describes an idle chat, even while cleanup of the previous worker still keeps Send disabled.
- **Request failed** also covers a failure of voiced playback.

Further runtime limits (not tested in game):

- When a blocking menu closes, the engine may still report it open by the time the queued render runs. The bar then stays hidden until another event renders it.
- The existing upstream `ChatPanel::requestRender` has no branch for a missing SKSE task interface. S33 did not change it, and status updates that start from the chat worker share that existing limit.

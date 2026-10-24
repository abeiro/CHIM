# S29 — Recent Context

Status: built and verified offline on `codex/prisma-shell`, on top of the uncommitted S28 Prisma shell. Evidence is under `D:/build/chim4-s29/` (`RESULTS.md`). No game launch, deployment, server change, new dependency or commit.

The Master Menu gains a **Recent Conversation** button. It opens a subpage that shows the lines from the latest chat panel session after that panel has closed. The subpage reuses the 3.0 menu styling. It works without a server connection.

## Behaviour

- The page calls it recent chat text from the latest chat this session: your accepted messages and presented NPC replies. It says the text is not saved, is cleared when you load or start a game, and does not show what was spoken or heard. It is not permanent history.
- Only completed lines in the panel's line list are kept: the player's line once the server accepted it, and an NPC reply once `present()` claimed it. Neither proves the page rendered it or that it was heard. Pending text and late, stale or cancelled replies are never added, because the session is already 0 before the lines are moved.
- At most 50 lines and 32,768 speaker and text bytes are kept, newest first. If older lines are dropped, either by these limits or earlier by the panel's own 50-line list, the page shows a note. The panel's drop flag is reset for each new session. Text is rendered with `textContent` only.
- A new chat session that was shown replaces the previous one when it closes, even if it was empty. A panel that never took focus (focus failure or an opening race) replaces nothing.
- The fence is the game instance ID plus the load generation, not the context or cell revision. An ordinary cell change keeps the lines. A save load or new game hides them and drops them on the next read. A session opened before a load and closed after it retains nothing. Opening the Main Menu clears them.
- No persistent storage, hotkey, polling, model or server call was added. The page still sends only the two existing commands (`open_chat`, `close`). Subpage navigation is local.

## Navigation and focus

A new menu session, or a hidden snapshot, always starts on the main page with the S28 default focus. With Chat available that is Chat; otherwise it is Recent Conversation. Recent Conversation focuses Back. Escape on the subpage goes Back and returns focus to the Recent Conversation button; like Back, it waits while a command is pending. Escape on the main page closes the menu as before. Tab cycles Close, the line list and Back on the subpage. A same-session snapshot keeps the page, focus and scroll position, and the list is rebuilt only when its lines change. Native focus ownership is unchanged.

## Native shape

- `src/features/chat/RecentConversation.h/.cpp` is a new, game-free class in `chim_transport`, so the retention, fence and bounds can be probed offline. It is used on the game thread only and has no lock.
- `ChatPanel` records the fence at opening and moves its lines into the buffer in `close()` after the mutex is released and after the turn is cancelled, the voice stopped and focus released, so a failure while retaining cannot leave focus or the turn behind. The Main Menu clears the buffer. `recentConversation()` returns a fenced copy.
- `MasterMenu` copies the snapshot when it opens, before the menu session is assigned. The chat panel is closed at that point, so the copy cannot change while the menu is open. The menu clears the copy on close.
- `MenuMessages` adds `recent: [{role, speaker, text}]` and `recentTruncated` to the snapshot. The page JSON limit rose from 8,192 to 98,304 characters. The worst-case encoded snapshot is 66,697 bytes.

## Contract adjustments

- The menu snapshot has two new fields. The S28 exact closed-snapshot probe expectation was updated for them, and the page still accepts a snapshot without them.
- The main page now has three buttons. When Chat is disabled, default focus is Recent Conversation instead of Close. Tab cycles Close, Chat and Recent Conversation. Three S28 browser assertions encoded the old two-button behaviour.

## Review corrections

After an independent review, a bounded correction fixed: the truncation note lost when the panel had already dropped lines; retention moved after the essential close cleanup and the menu copy moved before its session is assigned; this wording; S28 browser expectations for the third button; Escape on the subpage while a command is pending; and two header style points. Evidence is under `D:/build/chim4-s29/fix/`. A fresh review of the corrected code has not been run.

## Limits

Headless Chrome with a mock bridge is not PrismaUI/Ultralight. Actual Prisma focus, F9 and Escape in game, real save/load, new-game and Main Menu events, and the lifecycle of the native close and open have not been run. Only the game-free class and JSON were probed. Controller/VR, screen readers and the in-game scrollbar look are untested.

## Final review

Independent Opus 5.5 correction review passed with no blockers. Final evidence: 29/29 buffer probes, 36/36 menu/config probes, 55/55 S29 browser checks, 51/51 adjusted S28 browser regressions, x64 Release build and syntax checks. Codex reran the buffer probe, matched all 12 runtime source hashes and inspected screenshots. These are offline results; the game-dependent lifecycle and Prisma input remain untested. No deployment or publication.

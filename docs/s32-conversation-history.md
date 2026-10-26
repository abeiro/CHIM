# S32 — Read-only Conversation History (client)

The original S32 read path was implemented and checked offline with a native mock-HTTP probe, headless browser mock
bridge, disposable PHP/PostgreSQL integration fixture and x64 Release build. Later source adds optional inline
narration segments and the overflow-only deferred-Recent snapshot described below. The current changes were built
and checked with synthetic server projection and shipped-page browser probes. No installed Skyrim/PrismaUI or live
gameplay acceptance is established here.

The wire format is the server's S32 `POST /api/v1/game/conversation/history`, from the backend worker's contract
(`D:/build/chim4-s32/history-contract.md`) and the server's `Core/DialogueManager/ConversationHistory.php`. No fields
were invented. The questions that the first version left to the backend are now settled (see *Settled backend
rules*).

## What the player sees

The Master Menu has a fifth button, **Conversation History**, styled like the other 3.0 buttons. It opens a read-only
subpage:

- A note: *Read-only history for this NPC in the current game session. Up to 10 exchanges per page; oldest first.*
- A position line: *Newest N exchanges with Name (plugin · local form ID).* or *Older page K: N exchanges with ...*.
- One page of up to ten exchanges, oldest first. A page can hold fewer than ten, or none, and still have an older
  page. Each exchange shows *You:* and the player's text. Below that is the
  reply label (the server's stored `speaker_name` when valid, or *Someone*), the reply text and a tag. A reply may
  carry checked `segments`: dialogue remains the reply text and narration asides are shown separately with a
  *Narration:* label. Without segments the tag is **Spoken** or **Shown as text**; with segments it is **Dialogue
  spoken** or **Dialogue shown as text**. `delivery` still reports `spoken` or `presented` for the confirmed reply,
  not proof that every aside was heard. The list opens scrolled to the bottom: the newest exchange of the page,
  next to the page that follows it.
- **Older** replaces the page with the next older page. Pages are never added together. Older is disabled when the
  server says there is nothing older.
- **Newest** reloads the newest page at any time. That is the refresh.
- **Try again** appears after a failure (unavailable, stale, offline, or no answer within 2.5 s) and repeats the same
  page. It does not appear when the same request would only be refused again: `route_missing`, `no_worker`,
  `bad_request`, `identity_rejected` and `invalid_cursor`. For `invalid_cursor` the message says to press **Newest**,
  which recovers.
- **Back**, **Close** and Escape work in every state, including loading.

Messages cover these cases: no person, too far or not loaded, a dynamic (FF) reference, an unidentifiable person,
requesting, loading, offline, stale (*press Newest*), route missing, no worker, `invalid_cursor` (*that page could not
be found, press Newest*), `identity_rejected` (*the server refused this person's reference*), `bad_request` (*the
server refused the request; update CHIM*), `too_large`, generic unavailable, `unknown_character` (*no saved character
for ... yet*), and `empty`. An `empty` page with `has_more` says *This page has no exchanges that can be shown. Press
Older to keep reading.*, keeps Older enabled and is never shown as "no history". An `empty` page without `has_more`
says *No confirmed exchanges ... since this game was loaded* on the newest page and *There are no older exchanges*
on an older page.

Keyboard: opening the subpage focuses Back. While a request runs, all paging buttons are inert (`aria-disabled`, and
the section has `aria-busy`). The button that was pressed keeps the focus, so repeated Enter on Older never sends a
second request or loses the focus. When the last page arrives and Older becomes disabled, the focus moves to Newest.
Tab cycles Close, the scrollable list, Older, Newest, Try again and Back. Escape goes back to the main page, where the
focus is on the History button. All untrusted text is set with `textContent`.

Recent Conversation (S29) stays on its own subpage. It is the text of the latest chat, captured when the menu opens;
History is the server's confirmed record. A rare oversized History snapshot may defer sending Recent again, while
the page keeps the copy already accepted in that visible session for local Back navigation. The History note does not
repeat this distinction.

## Ownership

- **Native owns the target and the cursor.** The target is the person captured when the menu opened (S30
  `captureTarget()`, pinned for the session). The page sends only `{"action": "history_newest" | "history_older" |
  "history_retry", "session": N}`. Any extra member makes the command invalid.
- `history_newest` asks with no cursor. `history_older` is accepted only when the page on screen is a ready answer with
  `has_more` and a cursor. It then sends that page's `next_before_turn_revision`. Otherwise it is refused and logged,
  and the page is re-rendered unchanged. `history_retry` repeats the last request's cursor and page number, or asks
  for the newest page when nothing was requested. After `invalid_cursor` it asks for the newest page (page 1). After
  `bad_request` or `identity_rejected` it is refused and logged (`history_retry_refused`), because the same request
  would be refused again; the page hides Try again in those cases.
- Native never sends turn revisions or cursors to the page. It sends a page number instead: 1 is the newest page, and
  each Older adds one.
- Only one fetched answer exists at a time across NPC Details, Settings and History. A request for any one of them
  clears and cancels the other two. Recent Context is kept.

## Native pieces

| Piece | File |
| --- | --- |
| DTOs (`HistoryTurn`, `HistoryPage`, `HistoryRequest`, `HistoryResult`, `HistoryPageView`), `HistoryMessages`, `HistoryWorker`, `historyPageJson` | `src/features/history/ConversationHistory.{h,cpp}` (in `chim_transport`, no game dependency) |
| Commands `history_newest/older/retry`, snapshot member `history` | `src/features/menu/MenuMessages.{h,cpp}` |
| Session, cursor, page number, fences, one-answer rule, result task and recovery | `src/features/menu/MasterMenu.{h,cpp}` |
| Worker creation (process lifetime, like S30/S31) | `src/plugin.cpp` |
| Build | `CMakeLists.txt` (`chim_transport` sources) |

`HistoryWorker` works like `NpcDetailsWorker` and `SettingsWorker`. It has one thread and a 4 s exchange through the
shared bounded client, with the response capped at 64 KiB. It holds at most one waiting request (`submit()` replaces
it) and one request in flight. Its result slot keeps one result for the game thread. `cancel(generation)` drops
waiting, in-flight and untaken results. If the loop fails, the newest request that was not cancelled settles as
`unavailable/client_error` and later submits are refused. The notifier only queues one game-thread task (with an owed
flag for the recovery step). `MasterMenu::applyHistoryResult()` drops a result unless it belongs to the newest request
of the open session in the same context revision and load generation. A close, a load, a new game, a reconnect (the
context revision changes) or a new session cancels or discards it.

The server's response is at most 65,536 bytes, and the client caps the read at the same 64 KiB. Ten turns of
4-byte characters at every field maximum are only 47,706 bytes, but that is not the worst case: the server sends
U+2028/U+2029 as 6-byte `\u2028`/`\u2029` escapes, so it stops a page before a turn that would pass 64 KiB and sends
`has_more`. Nine maximal turns of U+2028/U+2029 are 63,785 bytes (probe); ten would be 70,826 bytes, which the server
never sends and the client would refuse. The turn count therefore varies, and the client accepts any count from 0 to
10. In the snapshot the native code writes those characters as raw 3-byte UTF-8. The earlier 4-byte-character probe
measured 100,842 bytes with a large Recent conversation and target, inside the menu's 128 KiB render cap. That
estimate predates narration segments and quote escaping. A later offline synthetic probe (not a game session) used a
64,085-byte accepted ten-turn page and 41 retained quote-heavy Recent lines: 131,184 bytes together, over the 131,072
cap. Native then retries a ready History snapshot once without Recent and with `recentDeferred: true` (64,653 bytes in
that probe); `memberRecent` is kept. menu.js keeps the Recent rows and truncation note it accepted earlier in the same
visible session, so local History Back and Recent still show them; with no such copy (new session, page reload) it says
Recent could not be shown instead of claiming there is none. A snapshot still over the cap turns History into
`unavailable/too_large`, like the other answers, and carries Recent again. The marker needs the matching native and
menu.js together: an older menu.js shows an empty Recent list after such a snapshot.

## Response validation (strict)

The client accepts a 200 only when all of the following hold:

- The top level, `context`, `target`, `history`, `page`, every turn, `player` and `npc` have **exactly** the
  documented members. An extra member (for example a turn ID, rid, speech ID or timestamp) makes the page invalid.
- `schema` is `chim.conversation_history/1` and `scope` is `current_load`.
- The context echo equals the request's fences. Any difference is `stale/context_mismatch`.
- Either the target is `known` with a positive `character_id` and status `has_turns` or `empty`, or the target is
  `unknown` with `character_id: null` and status `unknown_character`.
- `has_turns` has at least one turn. `empty` has none and may have `has_more` (every row of this page was skipped, or
  its only valid turn was withheld for size). `unknown_character` has no turns and no older page.
- There are at most `page.size` turns (any count from 0), and `page.size` is 10. `turn_revision` values are integers from 1 to 2^53-1,
  strictly ascending, and all below the request's cursor when there is one.
- `player.label` is exactly `You`. `player.text` has 1–500 code points, `npc.text` has 1–400 and `npc.label` has
  1–256. None of them may contain a C0 control character (U+0000–U+001F) or DEL (U+007F), exactly the server's
  `[^\x00-\x1F\x7F]` rule. C1 characters (U+0080–U+009F) are allowed, so a valid stored text cannot make the whole page
  invalid on those plain text fields alone. `delivery` is `spoken` or `presented`. A segmented reply has the additional
  checks below; acceptance of a plain string does not guarantee acceptance as a segment.
- `npc.segments` is optional. When present it is 1–8 exact `{kind, text}` entries with `dialogue` or `narration` kinds,
  a 400-code-point combined bound and a dialogue projection equal to `npc.text`. Malformed or unrecognized segments
  refuse the page. The server projects them only for a checked narration-format confirmed turn; the client renders
  them as inert text, not as an audio receipt.
- `page.before_turn_revision` echoes the request's cursor exactly: `null` for the newest page.
- `has_more` is a boolean. When it is false, `next_before_turn_revision` is `null`. When it is true, the cursor is an
  integer that is no newer than the oldest turn shown and strictly below the request's cursor. Paging therefore always
  moves backwards and ends, and a malformed or empty page cannot trap or loop the Older button.

Any other 200 is `unavailable/invalid_response`, and the page offers Try again and Newest. Errors map as follows:

| Answer | Client state |
| --- | --- |
| 404 or 405 | `route_missing` (no Try again) |
| 409 `stale_context`, `no_context` or `context_not_ready` | stale |
| 400 `invalid_cursor` | its own message |
| 400 `identity_rejected` | its own reason |
| other 400 | `bad_request` |
| 403 | `refused` |
| 503 | `server_unavailable` |
| no HTTP response | offline |

The page checks the snapshot again with the same rules (status and turn count, `hasMore` only for `has_turns` or
`empty`, C0 and DEL refused, C1 allowed), including segment shape and dialogue projection. It counts code points with
`Array.from` and rejects anything over the limits instead of cutting it.

## Settled backend rules

The first version listed five questions for the backend. The server code and the updated contract settle them:

1. **Cursor when rows are skipped.** The server's cursor is the oldest row it *scanned*, which may be older than every
   turn shown. The client accepts any cursor no newer than the oldest turn shown and below the request's cursor.
2. **Status of a page with no visible turns.** The server sends `empty` whenever `turns` is empty, with `has_more`
   when older rows exist; `has_turns` always has turns. The first client version had this backwards (it accepted
   `has_turns` with no turns and refused `empty` with `has_more`); this correction fixes it.
3. **Control characters in plain stored/display text.** The server's stored-text rule refuses C0 and DEL. The first
   client version also refused C1, so a valid plain stored text with for example U+0085 would have made the whole page
   invalid; this correction allows C1 in those fields. Checked segments also pass through InlineNarration and
   ResponseParser validation; do not infer segment acceptance from this plain-text rule.
4. **Exact members.** Unknown server fields still make the client reject the page; the explicitly supported optional
   `npc.segments` is the narrow later exception. A future schema change needs a new `schema` value or client update.
5. **Whitespace-only plain text** passes the stored/display field checks (1+ code points) and is shown as is. A
   checked narration segment must survive ResponseParser sanitization unchanged, so whitespace-only or altered
   segment text is rejected; this does not relax History validation.

## Checks run

Correction pass (2026-10-20). Copies of the files before it are in `D:/build/chim4-s32/client-fix/before/`.

- `D:/build/chim4-s32/client/build_release.bat`: an x64 Release `cmake --build` of `chim` and `chim_probe` in
  `D:/build/chim4-prisma-shell/native/build`. `ConversationHistory.cpp` and `MasterMenu.cpp` recompiled. Exit 0, no
  warnings (`/W4`). Log: `D:/build/chim4-s32/client-fix/release-build.log`.
- `D:/build/chim4-s32/client/history_probe.exe`, rebuilt by `build_probe.bat` against the new `chim_transport.lib`:
  **128 checks, 0 failures** (112 before). Output: `D:/build/chim4-s32/client-fix/history_probe.out`. Adjusted and
  added cases:
  - the invented fixture (`has_turns` with no turns) is now `empty` with `has_more`, on the newest page and on an
    older page, followed by the next older valid page;
  - `has_turns` with no turns (with and without `has_more`) is refused; `unknown_character` with turns or with
    `has_more` is refused; `empty` with turns is still refused;
  - a `has_turns` page of 6 turns with `has_more`;
  - C1 (U+0080, U+0085, U+009F) accepted in the player text, the reply and the label, also at 500/400/256 code
    points; C0 (U+001F) and DEL in the label refused;
  - a server-style body with escaped U+2028/U+2029: nine maximal turns, 63,785 bytes, accepted with `has_more` and the
    text intact; ten turns, 70,826 bytes, refused as over the cap;
  - all earlier request, paging-trap, shape, error, command, size and worker checks unchanged.
- `node D:/build/chim4-s32/client/ui/drive.mjs`: headless Chrome with a mock bridge fed the probe's native page JSON.
  **93 of 93 checks, 0 of 10 overflow measurements with overflow** (69 checks before). Output:
  `D:/build/chim4-s32/client-fix/drive.out`. Adjusted and added:
  - the empty-with-more page says *This page has no exchanges that can be shown. Press Older*, not "no history",
    keeps Older enabled, and Older then shows the next older valid page (10 exchanges, page 3);
  - a page of 5 exchanges with Older enabled;
  - C1 accepted in all three fields and shown verbatim; C0 and DEL refused; `has_turns` without turns,
    `unknown_character` with `hasMore` refused; `empty` with `hasMore` accepted;
  - `invalid_cursor`, `bad_request` and `identity_rejected` show their own messages, hide Try again and keep Newest;
    after `invalid_cursor`, Newest sends `history_newest` and page 1 is shown;
  - the short help text;
  - the nine-turn U+2028/U+2029 page shown in full (500/400 code points), no horizontal overflow and buttons on screen
    at desktop 1280×720, narrow 360×640 and short 1024×480;
  - every earlier check (paging, focus, timeout, max text at four sizes, main menu, Recent Conversation and NPC
    Details) still passes. The C1 case changed from "rejected" to "accepted"; the harness's later revision and request
    numbers moved up to make room for the new steps.

  New screenshots in `D:/build/chim4-s32/client/ui/shots/`: `s32fix-separators-{desktop,narrow,short}-*.png` and
  `s32fix-empty-more-{desktop,narrow,short}-*.png`. A page made only of U+2028/U+2029 shows as blank line breaks,
  which is what that text is.

The older wide regression harness was not run again; only the S32 driver above.

## Limits of the original correction pass (before integration)

- Not run in Skyrim or PrismaUI. Game-thread scheduling, the Ultralight rendering engine and real focus behaviour are
  untested.
- At that pass, not run against the S32 server. The client was checked only against the contract text, a reading of
  server source and offline fixtures. The later disposable integration run below added HTTP fixture evidence.
- `MasterMenu` paging, the one-answer rule, the fence drops and the new retry rules (newest after `invalid_cursor`,
  refusal after `bad_request` and `identity_rejected`) were reviewed and built but have no offline test. They need
  CommonLibSSE and SKSE. The browser checks cover the page side of the retry rules.
- The probe's U+2028 body imitates the server's escaping; it was not produced by the PHP server.

## Integrated offline verification (Codex, 2026-10-20)

After the client protocol corrections, the actual Windows HistoryWorker called the disposable S32 PHP/PostgreSQL fixture. The run passed 437 checks, and both previously failing defect checks now pass (empty page with an older cursor; C1 text accepted by the server). Evidence: D:/build/chim4-s32/integration/history_integration.final.out. Twenty actual response bodies and native MenuMessages render snapshots are retained under integration/responses and integration/render. The fixture on ports 18652/18653 was stopped after the run; live services were not changed.

This adds HTTP integration evidence to the earlier isolated probes. It does not verify Skyrim, PrismaUI/Ultralight, game-thread scheduling, or actual game focus. No deployment, commit, push or PR was performed.

Final S32 acceptance: independent Opus backend/client reviews found no remaining blockers. Browser checks using actual native-rendered server responses passed 129/129 at 1280x720, 360x640 and 1024x480 (D:/build/chim4-s32/browser-integration/results.json and shots/). The bridge/session and crosshair target were simulated; history payloads were actual fixture results. Corrected isolated suites passed 128 native and 93 browser checks. Server suites passed 58 API and 15 focused checks.

Release chim.dll is 1,494,528 bytes; SHA-256 41938e1dc6942ffe81ad4887cc97b880005435e6f0b6a5f3fd8e6c8f2d360bc8. chim_probe also built. Final diff checks passed. No claim of full-codebase coding-standard compliance; S32 changed code was reviewed, and earlier baseline gaps remain separate.

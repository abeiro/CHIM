# Server browser

This slice supplies a local browser shell for a fixed set of the configured
server's existing pages: Home, Request Logs, and the Roleplay pages for Diaries,
Background Life and AI Quest Manager. Those three are the server's own pages,
not native CHIM 4 windows; the packaged debugger is not offered. Background Life
has a native page too (`docs/design/background-life.md`); its Open on server and
History links open the server's page here.

## Supported destinations

`BrowserView::Page` is the allow-list. Each value maps to one fixed path below
the configured HTTP base, as chevo routes it in `ui/public/index.php`:

| Page | Path | Opened from |
| --- | --- | --- |
| `HOME` | `/ui/` | CHIM menu > Server Home |
| `REQUEST_LOGS` | `/ui/?section=control&tab=requests` | CHIM menu > Request Logs |
| `DIARIES` | `/ui/?section=roleplay&tab=diaries` | CHIM menu > Diaries |
| `BACKGROUND_LIFE` | `/ui/?section=roleplay&tab=backgroundlife` | Background Life page > Open on server |
| `BACKGROUND_LIFE_HISTORY` | `/ui/?section=roleplay&tab=backgroundlife&bgl_tab=history` | Background Life page > History > Open history on server |
| `QUEST_MANAGER` | `/ui/?section=roleplay&tab=questgen` | CHIM menu and CHIM Actions > AI Quest Manager |

`openFromMenu(page)` first takes focus from the CHIM menu. `openAfterHandoff(page)`
is for a window that already closed itself after checking that it owned the
keyboard (CHIM Actions). Both then wait, in checks on the game thread every
50 ms for up to 2 seconds, until the pause and focus of the closed menu have
lifted; a game menu or another CHIM window opening meanwhile, a load, or a
newer request drops the open. Neither accepts a path: an action name that is not on
the list is ignored by the calling menu, and `browser.js` refuses any URL whose
query is not one of the same six before it creates a frame.
A trailing `/api/v1` is removed from the base, matching the native API client.
Credentials, query strings, fragments, encoded separators, dot segments and
invalid ports are refused. No address is accepted from the page. No server URL
or private content is logged by this module.

The existing server page remains responsible for its data, validation, saves and
navigation. The local shell does not read its DOM, duplicate its API or grant it
a native command listener. Request Logs displays actual recorded requests and
results; it is not the legacy debugger's AI/TTS timing or file-log viewer.

## Appearance and close behavior

The original CHIM browser at donor commit `fc56996b5cb2189a20f103b5bce289486558f391`
created a remote view and injected an 80% by 80% window with content scaled to
80%. Its packaged `browser.html` was never opened. This shell follows the
reachable window's proportions, orange trim and scaling. It reserves a strip
for Close and a privacy notice so navigation cannot remove or cover them.
Below 900 pixels it uses 96% width and unscaled content for readable controls.

Close always opens a local confirmation, with Keep open focused. Cancelling
preserves the same remote document and its drafts. Confirmation sends the exact
opening receipt to native code; only a matching native close clears the frame.
Escape in the local shell opens or cancels that confirmation. Escape inside a
cross-origin page cannot reach the shell; use the persistent Close button.

The frame is absent before opening and removed on close. No private content or
draft is cached in local storage. Game ending forcibly clears it and discards
unsaved drafts. This does not cancel or roll back server saves already submitted.
The server's own conflict and unknown-outcome rules still apply.

The frame sandbox permits scripts, same-origin server API calls, forms and
dialogs. Popups, top-level navigation and downloads are not enabled. A link can
navigate the embedded frame to another origin. Use a normal browser for file
exports or links that open a new window.
This is a limited in-game access surface, not full web-browser parity.

## Required integration hooks

The shared integration owner must apply these together:

1. Add `src/ui/BrowserView.cpp` and `.h` to the plugin target in CMakeLists.
2. Include BrowserView in GameEvents; initialize with the other Prisma views
   and call `onGameEnding()` from the existing game-ending/load invalidation path.
3. Add menu actions for each page, calling `openFromMenu(page)` from the CHIM
   menu or `openAfterHandoff(page)` from a window that closed itself. Update the
   paired page versions.
4. Include `BrowserView::isVisible()` wherever existing modal-view admission
   checks prevent competing input, particularly ConfirmedTrading.
5. Package `browser.html`, `browser.css`, `browser.js` through the existing Data
   copy. No new shortcut, configuration key, route or database change is needed.

Do not add a Debugger control or any page outside the list. Native iframe loading, typing, scrolling, sandbox enforcement, modal
dialogs, focus release and game-load teardown still require game validation.
Desktop browser receipts are simulated and cannot establish those behaviors.

## Remaining native page prerequisites

The server pages above stand in for the original's native windows. A native
CHIM 4 window for each still needs:

| Original page | Missing current service |
| --- | --- |
| diaries.html | Owned durable entries and generation; exact author/playthrough identity; bounded people/entries/content reads; save/load visibility and revision rules. Entry audio separately needs content-version cache identity, cost and cancellation. Memory summaries are not diaries. |
| quest_manager.html | Authored quest representation, validation, generation/activation runner, stable quest/actor/playthrough identity, progress reads, cancellation and recovery. The private dialogue-bound journal observation is not a public quest catalog. |
| background_life.html | Enrollment/scheduler, actual activity/letters producer, scoped history, actor tracking/map calibration, spawn/delivery acknowledgements and recovery. Rumors also need owned storage, game-clock expiry/rewind policy and guarded editing. |
| debugger.html | Allowlisted byte-bounded redacted diagnostic reads and explicit timing provenance. The donor packaged page has no shipped caller; its Logs shortcut opens the remote control panel instead. |

Current chevo documents these boundaries in `ui/evidence/adventure-diary-contract.md`,
`background-life-contract.md`, `quest-agent-contract.md` and `debug-view-api-contract.md`.
The service browser does not modify the memory, diary or worker owners' systems.

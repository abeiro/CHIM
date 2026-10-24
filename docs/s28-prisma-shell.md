# S28 — Prisma chat and Master Menu

Status: built and verified offline on `codex/prisma-shell`, based on CHIM_4 foundation `aa3ac0e`. Donor presentation: CHIM `origin/unstable` `fc56996`. The dirty legacy checkout and ChimServer relationship work are untouched.

Restore the familiar 3.0 chat and Master Menu appearance while preserving 4.0 chat ownership, targeting, cancellation and context checks. The first menu contains Chat and Close, with a version title. Both views remain non-pausing. Opening the menu over chat is refused; it must not interrupt a reply. Menu-to-chat navigation releases only the menu's focus and resolves a fresh target through the existing chat logic.

## Checklist

- [x] Opus planning review and current source/architecture review.
- [x] Isolated worktree and bounded implementation ownership.
- [x] Chat presentation and menu page implemented by Opus.
- [x] Native menu, configurable key and safe focus/context handling implemented by Opus.
- [x] Independent Opus review and coding-standards check.
- [x] Offline browser, syntax, native build and relevant regression checks.
- [x] Final exact-source review and Google checklist readback.

No Skyrim, real providers, deployment, push or PR. No server changes or old Papyrus/backend engine import. Unsupported 3.0 controls, history, diaries, settings, HUD and game actions remain later stages. No new ESP or production dependency.

## Verification

Evidence is retained in `D:/build/chim4-prisma-shell/`. Checks will be recorded as they run. Native rendering, focus/hotkeys, controller/VR, game-thread callbacks and save/load remain in-game acceptance work; browser mocks and compilation cannot establish those outcomes.

## Controls and packaging

F8 remains the default Chat key. F9 is the default Master Menu key. Both are DirectInput codes configured through `[Chat] ToggleKey` and `[Menu] ToggleKey` in `chim.ini` (valid range 1–255). Duplicate effective keys disable the menu and preserve Chat. Zero is invalid and retains the default; it is not a disable option. The page supports Escape and named Close controls; native hotkey delivery while focused is still an engine acceptance check.

The menu is available without a server connection, with Chat disabled and a reason. Reconnect or another context change closes it. The Chat button uses the actor under the crosshair when the handoff runs; it never accepts a page-supplied actor ID. The menu does not open over an existing chat or another focused view.

All files stay under `Data/PrismaUI/views/CHIM4/`. A later authorized deployment must include chat.html/css/js, menu.html/css/js and images/chim-icon.png, plus the matching chim.dll. Preserve existing chim.ini values; omitted Menu settings use the new default. No `CHIM/` view folder or old bridge/Papyrus/backend commands are imported. CMake builds binaries but does not stage these UI assets into a mod automatically.

## Offline evidence

- Opus UI build: 51/51 headless Chrome checks passed with a mock native bridge. Chat, menu, stale/bad snapshots, hostile text, double submission, missing bridge, keyboard navigation and bounded conversation history were exercised.
- 114 post-change layout measurements at 800×600, 1280×720, 1920×1080, 360×640, 480×800 and 1024×480 found no unintended horizontal overflow or offscreen containers. A short-height log scrolling defect found in the first run was fixed and retested. Screenshots include before/after at matching sizes.
- Native baseline and changed Release builds passed with no warnings; chim.dll and chim_probe.exe are x64. The game-independent menu JSON/config probe passed 36/36; Codex reran it and both JavaScript syntax checks successfully.
- Independent Opus review found no blockers. The misleading crosshair wording and silent focus-refusal path were corrected in a small Opus pass, rebuilt and independently re-reviewed with no blockers.
- Chat JavaScript, chat/voice transport code and the Prisma SDK header remain unchanged. No extra model, server or recurring polling calls were added. The final DLL increased by 18,944 bytes over the comparable baseline.

## Standards and limits

New C++ files follow purpose/method comments, naming, four-space indentation, same-line braces, clear ownership and game-thread restrictions. CMake additions retain that file's existing tab style. The menu page follows the existing function-based chat.js style. Small shared lifecycle patterns remain repeated rather than introducing a new base class. These are recorded implementation choices, not blanket exemptions.

Headless Chrome uses a mock bridge and is not PrismaUI/Ultralight. Actual native focus transfer, cursor and gameplay input suppression, F8/F9 while focused, Escape interaction with Skyrim menus, load/reconnect callbacks, controller/VR, and the centred dimmed backdrop in game remain unverified. Screen-reader and visually captured keyboard-focus-ring evidence are also absent. Some rejected menu commands leave the page busy until its 2.5-second guard expires. History, diaries, settings, moods, target lists and other 3.0 controls remain later stages.

## Final verification

The final x64 DLL is 1,288,192 bytes; SHA-256 `0c3d7730d901cd36b1612b38c295e1724499773910adabca901e92f4dbb3e777`. The correction build recompiled ChatPanel.cpp and MasterMenu.cpp and passed without warnings. Independent correction review (Opus 5.5 session `28fe57d7-5a19-41be-a72c-17ff66b2699e`) confirmed the new notice preserves the stale-context and already-open checks, does not retry or steal focus, and leaves F8 unchanged.

All 19 changed runtime files matched `FINAL-SOURCE-HASHES.json` at final verification. UI source hashes match the independent review and the 51-check browser run. Codex confirmed the original chat JavaScript, chat/voice transport code and SDK header have no diff. The scratch native probe also covers JSON parsing and serialization, not only key settings; it does not exercise engine focus. `git diff --check` passed. The owned headless Chrome was stopped; no game/server process was started.

Google implementation checklist S28 was updated and read back, preserving S27. The canonical CHIM_4 checkout remains clean on `codex/chim4-foundation`; all new work is local and uncommitted on `codex/prisma-shell`. ChimServer and legacy repos are untouched. No deployment, push or PR.

For a later publication, stage 1 presentation changes and stage 2 menu integration can be reviewed separately; keep the menu page and matching native implementation together. Source assets and prose belong in Git; built DLLs, probes and screenshots remain evidence/build outputs outside the repo.

# S34 — Prisma MiniHUD

A small, read-only PrismaUI overlay in the top-left corner. It lists the nearby loaded
people as the game reported them **at one moment**: their name, rough distance and
whether they were alive, dead or in combat. It is a labelled snapshot ("Snapshot #N · not
live"), not a live roster. It does not say whether CHIM manages a person, what an AI is
doing or anything about profiles.

## Mapping to CHIM 3.0 (`fc56996`, read with `git show` only)

3.0's labels do not match its pages, so the mapping is recorded here:

| 3.0 menu button | Opens | What it really shows | CHIM 4 |
|---|---|---|---|
| **MiniHUD** ("nearby NPCs and their states"), `statushud` | `status_hud.html` (`ToggleStatusHUDPanel`) | Pipeline status, no list of people | Already reused as the S33 Status Bar |
| **Status Bar**, `overlay` | `overlay.html` (`ToggleOverlayPanel`) | Mode, model, slots and an "Active AI Agents" list, refreshed every 250 ms from `SpatialSnapshotManager` | S34 reuses only the agent list's look |

S34 takes the look of the overlay's list: the dark box, the amber left border on each row,
muted details and the amber count. It does not take the 250 ms polling, the spatial
snapshot manager, the agent status, targetable or active fields, the close button, the JS
command listener or the mode, model and slot sections. No 3.0 code was copied.

## What it shows

| Shown | Source |
|---|---|
| Name | `Actor::GetDisplayFullName()`, cleaned and cut to 96 bytes by `DisplayText::copy`; the page cuts it to 32 characters. An empty name shows *Unnamed* |
| Reference (only when two shown names are equal, ignoring case) | The runtime form ID, eight hex digits, in its own span so cutting the name never hides it |
| `~N m` | `ActorTargeting::targetReach` distance at capture ÷ 70 units per metre, rounded |
| Alive / Dead / In combat | `Actor::IsDead()` and `Actor::IsInCombat()` at capture; dead outranks combat |
| Count, "Showing the nearest 10 of N", "Not every loaded actor was checked" | The capture's own counts (see Limits). After a limited scan the count reads "N+" and the note reads "Showing 10 of N found · nearest among those checked", because people beyond the first 64 handles were not counted |

## Behaviour checklist

- [x] Off by default. **MiniHUD: On/Off** in the Master Menu switches it for the game process only. It is not saved, and there is no new hotkey.
- [x] Without PrismaUI, with a failed view or before its page loaded, the menu shows **MiniHUD: Unavailable** with the button disabled and no Refresh button.
- [x] Captured once when switched on and again only on **Refresh MiniHUD**. That button exists only while the MiniHUD is on. There is no timer, polling, per-frame capture, worker thread, model or server call.
- [x] Switching off drops the snapshot, so switching on again never shows an old list.
- [x] Cleared, not just hidden, when it no longer fits the game. A change of context revision (load start or end, new game, Main Menu, loading screen, cell change, connect or disconnect) or of load generation drops the list at the next render, which the existing context listener queues. An opening blocking menu drops it at once. Afterwards the MiniHUD shows "Snapshot cleared … Use Refresh MiniHUD". A stale list is never shown as current.
- [x] Hidden while switched off, unavailable, before a game is ready, or while a blocking menu is open. It uses the same blocking menus and the same per-menu `BlockingMenuSet` as S33, so with overlapping menus it stays hidden until the last one closes. A refresh under a blocking menu or outside a ready game reads nothing.
- [x] Passive. It never calls `Focus`, registers no JS listener, uses `pointer-events: none` and has no focusable elements. It sits top-left so the S33 Status Bar (top-right) can be shown at the same time. On narrow screens it moves below the Status Bar's tallest size.
- [x] Game-thread capture with nothing retained (see below). The page gets only copied values, built with `textContent`.
- [x] Recovery follows S33. Renders are merged into one queued task, and unchanged snapshots are dropped. A render that could not be queued or sent is owed to `GameEvents::applyDeferredWork()`. A failed render forgets the last snapshot sent, hides the view when Prisma still answers and logs `minihud_render_failed`. Its revision is used up, so the retry always carries a newer one. A failed capture becomes "could not be read" and logs `minihud_capture_failed`. Every capture admitted by the ready and blocking-menu checks takes a new capture number before the engine is read, so a failed read is shown under its own number; a refused capture takes none.
- [x] Chat, the menu and the Status Bar are unchanged apart from the two new menu buttons. No S33 file was edited.

## Capture

`MiniHud::readNearby()` runs on the game thread from a menu command:

1. It reads `RE::ProcessLists::GetSingleton()->highActorHandles` (the engine's high-process actors, which are the loaded actors near the player). It examines **at most 64** handles (`MiniHudModel::MAX_SCAN_CANDIDATES`), whatever the engine lists.
2. Each handle becomes a reference-counted `NiPointer<Actor>` that is released at the end of its loop step. Skipped: the player, deleted, disabled or not 3D-loaded actors, races without the `ActorTypeNPC` keyword (creatures and horses), and anyone outside `ActorTargeting::targetReach`, the chat's rule of same cell and ≤ 4096 units.
3. It copies the form ID, the cleaned name, the distance and the two flags. No actor, handle or pointer is kept.
4. `MiniHudModel::normalize()` drops entries without a form ID or with a bad distance, keeps the nearest entry for a repeated form ID, sorts the at most 64 entries by distance and then form ID, and keeps 10 (`MAX_ENTRIES`).

The worst case per capture is 64 handle lookups, the flag, keyword and position reads for each, and a sort of 64 items. That happens once per switch-on or Refresh. No timing was measured in game.

## Files

- `src/features/minihud/MiniHudModel.{h,cpp}`: portable normalization, state rules, JSON and the de-duplication check (in `chim_transport`)
- `src/features/minihud/MiniHud.{h,cpp}`: the view, the switch, capture and rendering (in `chim`)
- `Data/PrismaUI/views/CHIM4/minihud.{html,css,js}`: the overlay page
- Hooks: `MenuMessages` (`minihud` and `minihud_refresh` actions, `miniHud {available, enabled}`), `MasterMenu` (constructor, view fields, the two commands), `GameEvents` (init, context listener, menu sink, deferred work), `plugin.cpp`, `CMakeLists.txt`, `menu.html` and `menu.js`

## Checks (2026-10-20)

Scratch evidence is in `D:/build/chim4-s34` and is not committed. `client-before/` is the exact earlier tree. `implementation-notes.md` was written before the code. The folder also holds `s34-src.diff`, `s34-data.diff` and `s34-cmake.diff`, and `status-before.txt`/`status-after.txt` (the only change is the new MiniHUD files).

- **Native build:** Release `chim` and `chim_probe` in `D:/build/chim4-prisma-shell/native/build` (VS2022 x64), with no errors or warnings. Log: `native/release-build.log`; hashes: `native/artifacts-sha256.txt`.
- **Portable probe** (`probe/minihud_probe.cpp`, before the review corrections below, linked against the rebuilt `chim_transport.lib`, `/W4` clean): **57 of 57**. It covers duplicate names with distinct IDs, a repeated ID, equal-distance tie-breaks, invalid entries, name limits, the display limit (15 found, 10 shown), the scan limit (80 candidates, 64 examined), all fences (older or newer revision, load generation, no snapshot), hidden states, empty and unavailable captures, invalid UTF-8, the JSON size with ten 96-byte names, and de-duplication. A stand-in follows `MiniHud`'s lifecycle and `render()` order: switch on and capture, no capture without Refresh, context and load clearing, overlapping blocking menus, a refused capture under a menu, a throwing render followed by an owed retry with a newer revision, switch off, ignored refresh while off, and a not-ready game. It also checks `MenuMessages` parsing and JSON for both commands. `samples.json` holds real native JSON for the browser checks.
- **S33 regression probes**, rebuilt in `probe/s33/` against the new library: status probe 61 of 61, fix probe 29 of 29.
- **Headless Chrome with a mock bridge** (`ui/drive.mjs`, a new profile folder; nothing deleted): **93 of 93** before the review corrections, and no overflow in 17 measurements. Results are in `ui/results.json` and screenshots in `ui/shots/`.
  - MiniHUD page: every state from the real native JSON, same names kept apart with a visible reference, Unnamed, engine states, rejection of 25 malformed or contradictory snapshots (repeated reference, wrong counts, a truncation flag that does not match, bad reference, state, distance or name, more than 10 entries, oversize), stale revisions, markup and control characters shown as text, hiding that clears everything, no pointer events or focusable elements, and no timer, frame or network API.
  - Layout: fits at 1920×1080, 1280×720, 1024×480, 800×600, 360×640 and 420×640 with the largest content, and does not overlap the largest S33 Status Bar at any of them.
  - Master Menu: Unavailable/Off/On, Refresh only while on, the commands sent, focus kept while a command is pending and moved off a removed Refresh, a malformed `miniHud` rejected, a closed menu, both switches on together, Tab order, and the existing Recent, NPC Details, Settings, History and Chat buttons.
- **Source only (not executed):** `readNearby()` and the CommonLibSSE-NG calls, the `noexcept`/catch structure of `MiniHud`, the missing-task-interface path and the `static_assert`s.

## Independent review and corrections (2026-10-20)

A separate read-only review of the S34 change passed it with low findings only and no blocking defects. Corrections:

| # | Finding | Result |
|---|---|---|
| 1 | `MiniHud::capture()` took the capture number only after `readNearby()` returned, so a thrown read was shown as "unavailable" under the previous number (or #0) | **Fixed.** The number is taken before the read for each admitted capture. Captures refused while not ready or under a blocking menu still take no number and read nothing |
| 2 | After a limited scan the count and "Showing the nearest 10 of N" claimed a full count and the globally nearest people | **Fixed** in `minihud.js` only: the count shows "N+" and the note "Showing 10 of N found · nearest among those checked". The existing partial-scan note, the DOM and the JSON are unchanged |
| 3 | Unnamed `1.0e6f` distance cap in `MiniHudModel::derive()` | **Fixed:** `MAX_SHOWN_DISTANCE_UNITS`. The redundant name-length guard was left as is |
| 4 | Very short viewports can clip the box without indication | **Open, low.** Recorded under Limits |
| 5 | No S34 document or in-repo probe at review time | **Resolved** by this document and the scratch probe and browser driver described above. No committed test harness was added |

Correction checks (scratch, in `D:/build/chim4-s34/fix/`; pre-fix copies of the probe and driver are kept there):

- **Native build:** Release `chim_transport`, `chim` and `chim_probe` rebuilt with `MiniHud.cpp` and `MiniHudModel.cpp` recompiled and exit 0. Log: `fix/native/release-build.log`.
- **Portable probe:** **62 of 62** (`fix/probe/probe-output.txt`). The stand-in now mirrors the corrected capture: a failed read gets a new number, a second failure another one, the next good capture the one after, and a not-ready or blocked refresh takes none. `samples.json` is byte-identical to the earlier run. The stand-in copies `MiniHud::capture()`; the real function was only compiled, not executed.
- **Headless Chrome:** **95 of 95**, no overflow in 17 measurements (`fix/ui/ui-run.log`, `fix/ui/results.json`, `fix/ui/shots/`). New checks: a limited, truncated scan shows "12+" and the qualified note with the partial-scan note; a limited scan without truncation shows "4+" and no truncation note. The unlimited truncation copy is unchanged.

## Limits (not proven)

- **Not tested in game.** Nothing ran in Skyrim, SKSE or PrismaUI. Unverified there: the actor list's contents and order, the `ActorTypeNPC` filter on modded races, `IsDead`/`IsInCombat` timing, Prisma z-order with the menu, chat and Status Bar views, input passthrough and the cost of a capture.
- Reading `highActorHandles` on the game thread from an SKSE task follows CommonLibSSE-NG's own `ForEachHighActor`, which also takes no lock. No engine proof was gathered that the list cannot change during the loop.
- Only the first 64 high-process handles are examined. If the engine lists more, nearer people beyond them can be missed, and the MiniHUD then says "Not every loaded actor was checked". People in low or middle process lists are not read.
- Distance and state are from the moment of capture. Moving inside the same cell does not clear the snapshot, which is why it is labelled "not live".
- Opening any blocking menu (for example the inventory) clears the snapshot; the player must refresh afterwards. This is intended.
- Below about 360×300 the box can be clipped without any indication (`overflow: hidden`; recorded at 320×240 in `ui/results.json`, informational only). Accepted as a low finding, not fixed.
- The Master Menu's existing scroll area now holds eight main buttons; on 1024×480 the MiniHUD buttons are below the fold (as S33 already noted for its own button).
- A render that keeps failing logs `minihud_render_failed` on each retry. Retries happen only on existing game events, but the log line is not rate-limited (as in S33).

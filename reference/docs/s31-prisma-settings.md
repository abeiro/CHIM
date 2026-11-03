# S31 — Prisma Settings (client)

The original S31 read path was implemented and checked offline: native probe with mock HTTP, a native integration
run against the disposable local fixture on 127.0.0.1:18643, real headless Chrome with a mock bridge fed real fixture
answers, and an x64 Release
build. The current page also offers a guarded global inline-narration edit when the server supplies that capability.
The original checks below do not validate that later write path. Neither path was verified in Skyrim or installed PrismaUI.

The read wire is `POST /api/v1/game/settings/read`; the later closed write uses
`PATCH /api/v1/game/settings/inline-narration`. Current client and ChimServer source, rather than the historical
`chimserver-npc-profiles` worktree, define these additive fields and the write rules.

## What the player sees

The Master Menu has a **Settings** button. It opens a subpage whose model, task and speech rows are read-only:

- A note that the page describes how models and speech are configured on the CHIM server, and that a model assigned
  to a planned task is stored only; that task does not run yet.
- A scope line. With an identifiable person from menu opening: *Effective settings for Name (plugin · local form
  ID)* when the server knows the character, or *CHIM has no saved character for ..., so global settings are shown*.
  With no person, a person too far or not loaded, a dynamic (FF) reference or an unidentifiable one, the line says why
  and that global settings are shown. Global settings never need a person.
- **Dialogue models**: Standard, Fast, Powerful, Experimental, each with its connection label and model ID, *No model
  assigned*, or *Unavailable:* and the reason in words, followed by its source (*Global*, *Preset: preset label*,
  with *(archived)* when archived, or *NPC override*). These are display words only; the wire values stay `global`,
  `profile` and `character`. The scope line says each value comes from *the global settings, the assigned preset or
  an NPC override*.
- **Supporting roles**: every role the server lists, the same way.
- **Tasks**: each task's label, how it is assigned (*Follows Role: connection*, *Own model: connection*, or *No model
  (turned off for this task)*), its source, and *Live* or *Planned — stored only, does not run yet* with the server's
  note.
- **Speech**: on/off, speech model, language, speed and temperature (*Not set* when absent), each with its source, and
  the voice status in words (the S30 wording).
- **Saved inline narration** and **Native availability**: the saved global mode and whether this client can present
  it with the current speech mode and voice. An unavailable native mode does not silently change the saved value.

Only the global inline-narration mode can be explicitly edited when the read answer includes `narration_edit` and a
write worker is available. Save offers **Off**, **Show as text only** and **Read dialogue and narration in character
voice**. A saved default-narrator mode is shown as unavailable; it stays saved until the player chooses and saves a
supported replacement. The page never offers edits to the other Settings rows. It does not show endpoint, connection
ID, credential, API key, voice ID, character ID, raw settings or the global compare-and-set revision.

Request states: requesting (the command waits for native), loading, ready, unavailable (route-missing, no-worker,
refused-reference and generic wording), stale, offline, and the two answered-but-empty states *not set up yet*
(`not_initialized`) and *could not read the global / the preset's / this NPC override's saved settings* (`invalid_state`).
Errors offer **Try again**, except `route_missing` and `no_worker`; nothing retries automatically. **Back**, **Close**
and Escape work in every state, including loading. Tab cycles Close, the scrollable body, Try again and Back on the
subpage, and Close, Chat, Recent Conversation, NPC Details and Settings on the main page.

## Flow and fences

1. The target is the S30 one: `MasterMenu::captureTarget()` runs once in `openMenu()` before `Show`/`Focus`, and is
   never re-read.
2. The page sends `{"action":"settings","session":N}` only when the subpage opens or Try again is pressed. It never
   supplies a target, name, URL or ID.
3. `MasterMenu::requestSettings()` (game thread) re-checks context revision, readiness and load generation (a change
   closes the menu), clears the NPC Details answer (see *Snapshot size*), cancels the previous Settings request,
   assigns a new request generation (global, never reset) and submits
   `{game_instance_id, client_id, context_revision, load_generation, target}`. `target` is
   `{rid, plugin, local_form_id}` when the captured target is `ok`, and `null` otherwise. No connection → `offline`;
   no worker → `unavailable/no_worker`; a refused submit → `unavailable/not_submitted`.
4. `SettingsWorker` (`src/features/settings/PrismaSettings.*`) is a copy of `NpcDetailsWorker`'s pattern: one
   thread, one waiting slot, one request in flight, newest-generation replacement, `cancel()` cut-off, one result
   slot, contained notifier, abort recovery (`abandonAfterAbort()` ends the newest uncancelled request as
   `unavailable/client_error` and refuses later submits). HTTP goes through `makeApiClient()` (configured host/port,
   2 s connect, 2 s I/O, 4 s total, no keep-alive, no redirects, no proxy, no `Origin`) with the response cap raised to
   64 KiB.
5. `SettingsMessages::readResponse()` checks the schema, the exact context echo (otherwise `stale`), that
   `target.status` is `none` for a null target and `unknown`/`known` otherwise, and every field: the four slots in
   order, at most 8 roles and 16 tasks, registry keys (`[a-z0-9_]`, ≤ 64 bytes), source/state/reason/status/
   selection/voice-state enums, connection label ≤ 64 Unicode code points (the server's rule; so ≤ 256 UTF-8 bytes,
   counted after the JSON parser has rejected invalid UTF-8), task label ≤ 64 bytes (ASCII registry labels), model ≤ 128, task note ≤ 512, preset label ≤ 1024 bytes, language tag
   ≤ 35, speed/temperature finite in [0, 100] or null, and no C0 control characters in any string. A non-resolved
   `settings.status` must have empty lists and `speech: null`. Anything else is `unavailable/invalid_response`.
   404/405 → `route_missing`; 409 stale/no/not-ready context → `stale`; 400 `identity_rejected`/`invalid_target` →
   `identity_rejected`; 403 → `refused`; 503 → `server_unavailable`; unreachable → `offline`. The character ID is
   checked for shape and dropped. Current reads may also carry saved global `narration` and a validated
   `narration_edit` capability with its revision; invalid present values refuse the view, while omission by an older
   server is treated as unavailable rather than guessed to mean Off. Native adds `nativeSpeechMode` from its local
   capability when projecting the page. The global revision stays native and is not exposed in the page snapshot.
6. The notifier only queues one game-thread task (`memberSettingsQueued`); if that fails, `memberSettingsOwed` is set
   and the existing recovery step (`applyDeferredRender()`) applies it later.
7. `applySettingsResult()` shows a result only for an open session, in state `loading`, with the same request
   generation, while the menu's context revision and load generation still hold.
8. A deliberate **Save** sends only `narration_save` with this menu session, Settings request and one allowed mode.
   Native supplies the held game/context fences and expected global revision to the dedicated write worker. It accepts
   a success only after a matching 200 acknowledgement with a newer revision. A refusal, uncertain result or UI
   timeout keeps the draft but blocks another Save until **Refresh** obtains a fresh read; no write is replayed
   automatically. Refresh is disabled while Save is pending. Back or Close can stop showing a result, but cannot undo
   a write already sent to the server.

Close, load, reconnect and session change close the menu, which cancels the request and clears the page state. Back
sends `settings_back` with this session and Settings request; native clears the matching Settings answer so a late
result cannot publish into the hidden view. An already-sent narration write may still commit on the server. Reopening
sends a new read; the page only shows an answer whose generation is newer than the one seen when it opened.

## Snapshot size

The original S31 measurements below cover the read-only fields at that time. They are historical fixtures, not a
current worst-case proof after the additive narration fields. The menu carries bounded Recent and at most one fetched
answer:

- **One fetched answer at a time.** Requesting Settings clears the NPC Details answer (state back to idle, its
  request cancelled) and requesting NPC Details clears the Settings answer. Each subpage always asks again when it
  opens, so nothing the player could see is lost, and the S29/S30 retry and stale behaviour is unchanged. The NPC
  target stays in the snapshot.
- **Original measured cases.** With every Settings list and string at its cap and filled with `"` (escaped to two bytes), a
  32 KiB quote-filled recent conversation (50 lines), a 256-byte quoted target name and maximal tokens, the snapshot is
  **108683 bytes** (Settings part 39519 bytes). With every connection label instead at 64 four-byte emoji (256 raw
  bytes each; the page JSON keeps UTF-8 unescaped), the snapshot is **112395 bytes** (Settings part 43231 bytes,
  server answer 43388 bytes against the 64 KiB response cap). Control characters are refused natively, so no string
  can escape to six bytes per character.
- **Native enforcement.** `MenuMessages::MAX_RENDER_BYTES` is 131072 bytes and is checked in
  `MasterMenu::render()`. An oversized filled Settings answer becomes `unavailable/too_large` before publication;
  if the rebuilt snapshot is still too long, nothing is sent. The page also checks its JavaScript string length,
  which is not the same as native's UTF-8 byte count. The later History-only deferred-Recent retry is described in S32.

## Files

- `src/features/settings/PrismaSettings.h/.cpp` (new, `chim_transport`): DTO, request builder, response validator,
  page JSON, worker.
- `src/features/menu/MasterMenu.h/.cpp`: `settings` command, request, result application, answer clearing, render
  size check, cancellation on close, owed-task recovery.
- `src/features/menu/MenuMessages.h/.cpp`: `SETTINGS` action, `settings` snapshot member, `MAX_RENDER_BYTES`.
- `src/json_http.h`: declaration of `settingsPageJson()`.
- `src/plugin.cpp`: creates the process-lifetime worker next to the NPC Details worker.
- `CMakeLists.txt`: adds the new sources to `chim_transport`.
- `Data/PrismaUI/views/CHIM4/menu.html/.js/.css`: button, subpage, validation (connection labels counted in Unicode
  code points, not UTF-16 units, and refused with control characters), rendering with `textContent` only, compact main
  buttons on screens under 560 px high, and Settings-only wrapping (`minmax(0, 1fr)` value column, `overflow-wrap:
  anywhere` on terms and values) so long labels, model IDs, preset names, role keys and notes wrap instead of
  scrolling the box sideways. Nothing is clipped or hidden.

## Offline proof (2026-10-20 correction pass)

Evidence is in `D:\build\chim4-s31\fix\` (earlier failing logs kept in `fix\prev-failure\`).

- x64 Release `chim` and `chim_probe` built with no warnings (`release-build.log`).
- Native probe (`settings_probe.exe`, adapted): 108 checks, 0 failures. Covers 64 accepted / 65 refused code points
  for accented, CJK and emoji labels, a control character, the 64-byte task label cap, and both size bounds above.
- Integration (`integration\build.bat`, then `settings_integration.exe` against the disposable fixture, fence
  a3x16 / c4x16 / rev 4 / load 3): 115 checks, 0 failures (`integration-result.txt`). The two Unicode label checks
  that failed before (113/115) now pass. Only read-only `settings/read` requests were sent; nothing in the fixture
  was changed.
- Browser (`ui\drive.mjs`, headless Chrome, mock bridge): 46/46. The ready pages are real fixture answers for global
  and the known NPC K1, converted by `page_from_fixture.exe` through `SettingsMessages::readResponse` and
  `settingsPageJson`. Checks: Preset / NPC override wording, 64 accepted / 65 refused emoji, CJK and accented
  labels, control characters, the task label cap, `settings-body` `scrollWidth <= clientWidth` and no page overflow
  with cap-length unbroken text at 360x640, 480x800, 1280x720 and 1920x1080, and Recent / NPC Details / Settings
  navigation. The S28 gallery was not repeated.

## Limits

- Not deployed and not verified in Skyrim/PrismaUI or against a live server; the native and browser checks use the
  local disposable fixture.
- The response does not echo the target identity; the pinned target, single worker, request generation and context
  fences tie each HTTP answer to its request.
- An exchange in flight is not aborted on Back or Close (bounded by 4 s), as in S30.
- Worker abort recovery has the same best-effort limits as S30 (`settings_recovery_error stage=take` when the worker
  mutex itself fails; MSVC Debug `noexcept` string moves).
- Role keys are shown as words from the key (`background_roleplay` → *Background roleplay*); the server sends no
  role labels.
- Opening Settings drops a shown NPC Details answer and the reverse; with the page's always-refetch rule this is not
  visible, but a native log reader will see the cancelled request.
- The measured bound depends on today's caps; raising a recent, NPC or Settings cap needs a recheck.
- The original S31 probe and fixture results are dated read-path evidence. Current narration edit behavior above is
  grounded in current source; no installed PrismaUI, live server write or game acceptance is established by this
  document.

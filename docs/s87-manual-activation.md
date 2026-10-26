# S87 — Manual AI Activate opens existing controls

The optional keyboard shortcut opens the exact crosshair NPC's existing current-load activation controls in Master Menu. It performs a read-only status request, not a preference toggle, discovery or NPC Details request. Choose Automatic, Always enabled or Excluded and Save explicitly through the existing S61 guarded path. Always enabled still needs fresh normal discovery/approval; a new load resets Automatic. This is not legacy gameplay-toggle parity.

Set `[ManualActivation] ToggleKey=<decimal keyboard code>` in chim.ini while Skyrim is stopped, then restart. Omission defaults unbound;0/-1 explicitly unbind; strict1..255 parsing matches the existing controls. Invalid input disables only this shortcut. Chat/Menu/Voice keep precedence and a collision disables Manual only. Configured/effective/source/reason are visible in the existing read-only Controls row. No live editor, legacy-save binding import, ESP or new endpoint/schema is added.

One existing MasterMenu key sink handles both keys. A valid Manual key can create/reach the view with Menu unbound. Opening captures the ordinary NPC's RID and placed provenance before focus; existing reach/provenance/context/load checks fence status, Save and result use. There is no nearest/name fallback. An open menu keeps its selection and draft; repeated keypresses do not replace them. Chat or another focused view is not displaced. Missing Prisma/DOM/server, unsupported/no target and missing status remain truthful unavailable states; no local readiness is invented.

The additive native activationEntry field selects the NPC page only on opening a new session. Later renders do not force navigation back from another page. Paired assets are required for the direct route; older UI accepts the additive fields but opens its normal main page. Missing binding metadata from an older native build shows unavailable details. The shortcut never supplies identity/revision/preference through JavaScript. Existing explicit Save sends only session/preference, while native supplies identity and validated compare-and-set revision. Existing conflict, close, reconnect and load rules remain; a sent Save may commit even if its view closes.

## Offline validation

- Release x64 DLL and CLI build, input diagnostics off.
- 348 compiled checks:320 existing S83 fake capture/driver/lifecycle/config/wire checks and28 new Manual binding/wire checks; zero real audio-device opens.
- 45 existing S61 protocol/worker-subset checks with fake responses, including identity/context/load echo rejection, independent slots, stale generation/cancelled results, queued Save cancellation, unreachable/old server and bounded commands. No HTTP service or provider was used.
- 54 exact-source browser checks at1280x900 and360x640: direct navigation/focus, read-only opening, explicit preference Save, pending guard, same-session navigation, metadata/collision/compatibility, unavailable/no-target states, reset disclosure and narrow reach/overflow; zero network requests and no JavaScript errors. Screenshots were visually inspected. These are synthetic browser snapshots, not native Prisma proof.

Game-thread crosshair selection, actual keyboard/focus/menu timing, native Prisma rendering, current-load actor approval, physical input and in-game performance remain unverified. No microphone, provider, laptop, game, installed INI, deployment or package was touched. Wait/Halt remain unavailable; the S86 engine-ownership gate did not pass.

## Coding standards check

Reviewed the complete scoped diff for four-space/same-line-brace style, camelCase additions, purpose/method comments, explicit state/error handling, startup ownership, bounds and game-thread affinity. Reused existing capture, menu session, activation worker, CAS and input registration; added no helper/framework, polling or production dependency. Native opening reads status only; existing server and speech/PTT sources are unchanged. Historical standards gaps outside the diff remain. Claude's known weekly quota prevented the UI pass; the authorized Codex fallback implemented/reviewed this slice without another retry. Build success is not a standards or gameplay certificate.

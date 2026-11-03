# C2 current-load activation controls — S61

NPC Details offers Automatic / Always enabled / Excluded for the actor selected
when the menu opened. This is current-load interim behavior: a new load resets
Automatic. Always enabled still needs normal fresh discovery and cannot locally
make an unavailable actor ready. Excluded cannot be re-added by discovery. No
persistence, proximity scanning, grace policy or new hotkey.

Status uses the activation route's new read-only `status` operation. Inspection
creates no actor, receipt or character, and never approves/discovers. An unknown
saved profile does not block excluding the selected actor. Existing saved
roleplay/Custom/settings remain read-only.

The page submits session plus allowlisted preference on explicit Save, never a
target/revision/context. Native supplies captured rid/provenance, client/context/
load, request ID and validated server revision, re-resolving the exact selection
on the game thread before submission/result use. No crosshair retarget/name match.

Two instances reuse NpcDetailsWorker with independent immutable routes, queues,
callbacks, cancellation and generations. Only game-thread scheduling is coalesced.
One bounded status call on open/reopen/explicit refresh; no polling. A409 disables
Save until manual refresh, preserving the draft while showing fresh saved state.
New sessions/actors/loads discard old drafts/results. Close cancels queued work
and drops results. A save already sent may commit; reopen reads server truth.

Pair native/server/HTML/JS/CSS. Old server status failure is unavailable, never a
discovery fallback. Existing clients retain discovery. No schema, version,
default/INI, narration or persistent ownership change.

Evidence: real server42/42; compiled actual HTTP/protocol/commands/workers54/54;
non-owner runtime38/38 using documented grants; PHP lint3/Node syntax/diff checks
and x64 Release DLL/probe. Browser1280x720/390x844 previews cover keyboard/manual
save, pending Close, conflict/refresh/draft, same-name references, old-session
rejection, load reset, unavailable states and saved-profile coexistence, without
horizontal overflow. No new repository test files. Claude remained usage-limited;
the permitted Codex UI fallback ran and its changes were reviewed.

All game selections/callbacks are synthetic here. Actual MasterMenu game-thread/
Prisma execution, physical input, gameplay and heard audio remain untested. No
provider, installed deploy/package, laptop, commit/push or PR. C2 supersedes the
earlier C1 DLL in the shared build output; pre-C1 S57 DLL/S58 original assets and
frozen S52/S54 remain preserved. C1 source/historical offline evidence remains;
S53 invalid originals are not restored. See the paired server document for details.

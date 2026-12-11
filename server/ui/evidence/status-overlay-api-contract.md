# Pipeline status and overlay APIs

Pinned donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
This traces `ui/api/chim_status.php`, `chim_overlay.php` and
`lib/pipeline_status.php`. It is distinct from native recorded server status.

## Pipeline polling can mutate state

The status API reads four stages from one shared status file. Missing/unreadable
or invalid file content yields default inactive flags with current wall-clock
time. Polling clears all stages when any is active and the update is more than
30 seconds old. It then adds legacy mode, compact-chat and connector labels from
database configuration. The connector label lookup uses the selected numbered
profile slot and matching connector column, not the native effective NPC route.

The helper writes via a shared temporary pathname and rename. Its stage flags
have no request, active-playthrough or client-load identity. A successful poll,
fresh default timestamp or cleared flag is not completion/cancellation proof.
The source trace does not certify concurrent-writer behavior.

## Overlay projection

The overlay combines mode/Rechat settings, numbered profiles and connector names,
player name, visual-context availability and nearby-agent names. Visual context
is checked against the latest legacy location event, matching stored location
text with lock/age eligibility; it does not run image generation in this handler.

Nearby agents come from the latest infonpc_close event, splitting slash/pipe text,
stripping a trailing status suffix, excluding player/narrator names, deduplicating
and limiting to 20. That is a latest name-based snapshot without explicit
playthrough/session freshness. Names and wall-clock response time do not bind
native actor identity or establish current physical presence.

## Bounded evidence and native decision

Three extracted PHP groups passed using fake clock/files:

- Missing status yields fresh inactive defaults without runtime observation.
- Active flags survive exactly 30 seconds but polling clears them at 31 seconds.
- Name cleanup strips delimiters and one recognized trailing status suffix;
  stacked suffixes are not all removed in one call.

No real status file, database row, actor observation or pipeline flag was read or
changed. External `chevo-web-status-overlay-contract` retains three pinned source
hashes and `pure-results.json`. Full producer/caller and concurrency validation
remain open.

Native Home explicitly displays recorded server state; it is not this pipeline
HUD. The user choice is pending: retain a pipeline-HUD blocker or plan scoped
runtime telemetry with request/session identity, real stage producers, stale and
unknown states, cancellation/completion provenance and bounded read behavior.
Overlay projection also requires exact native identity and observation scope.
No timer-based clearing or invented online/idle indicator is added. Independent
review and native/browser/game acceptance remain open. No merge or deployment.

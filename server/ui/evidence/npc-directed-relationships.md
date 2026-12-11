# Directed relationships inside the NPC editor

Saved NPCs now host the existing native relationship editor in their
Relationships tab. Previously that tab exposed legacy text and a link to the
Playthroughs screen. The link remains available; the embedded editor uses the
same playthrough/pair API, values, revisions and unknown-write handling.

## Selection and separate drafts

- Playthrough choices load only when opened, in complete 50-row pages ordered
  by UUID. A typed/off-page ID is retained, with one bounded correction when a
  page becomes stale. No active playthrough is silently selected.
- Opening a playthrough verifies its exact UUID before mounting the pair editor.
  It starts with the current saved NPC's character ID as source; the existing
  target picker and Switch direction remain available. Names are literal text,
  not actor identities or guessed runtime references.
- The relationship controls live outside the NPC record form and follow the
  Relationships tab's visibility/ARIA controls. NPC Save and Save relationship
  remain separate operations. Pair work does not replace the NPC record draft.
- Pending scope reads suppress duplicates and cannot repaint after navigation.
  Scope verification failure keeps the existing pair draft. A pending pair save
  or saved-state check blocks scope changes; dirty/unknown state requires an
  explicit discard decision that notes the original save may still finish.
- Incomplete relationship capability metadata shows unavailable state without
  creating a picker or querying playthroughs. Existing playthrough-editor calls
  use the original behavior; source preselection is optional.

There is no new relationship storage, endpoint, activation, worker, prompt
consumer or identity mapping. Bulk Build Relationships, summary presentation,
change history and complete donor relationship-field parity remain separate.
Legacy relationship text still does not set directed pairs.

## Evidence

On 2026-11-14:

- Eleven full-module simulated-DOM groups passed with native catalog metadata:
  lazy reads, form separation, paging/off-page IDs, exact initial source/literal
  name, revision-checked pair write, preserved NPC draft, refused/failed scope
  changes, duplicate/late reads, mismatched UUID refusal, stale-page correction,
  pending/unknown saves and incomplete capability metadata.
- The 49 existing NPC filter/editor simulated-DOM scenarios passed against the
  current modules. These include existing NPC controls and category behavior;
  they are not browser or visual acceptance.
- Real isolated HTTP composed the full current modules with native catalog,
  NPC/settings and playthrough/pair reads. One PUT persisted the exact directed
  pair at revision 1. A fresh GET confirmed it; reverse direction and a second
  playthrough remained unsaved. The NPC's separate local draft remained local.
- Eleven owned-fixture assertions passed: UTF8, exact served app/NPC-module
  bytes, native NPC shell/module at root and two nested mounts, successful DOM/
  HTTP composition, one physical pair row, unchanged owned NPC/profile fields
  and unchanged shared NPC rows. The composition reports four workflow groups.
- Four backend classes matched current Git blobs. The owned HTTP server on
  55984 stopped and its random schema was dropped in `finally`; shared server
  55983 remained running. No production runtime was changed.
- Both JavaScript syntax checks and whitespace checks passed. No repository
  tests or dependencies were added.

Controller artifacts are under `chevo-web-npc-directed-relationships`, outside
Git: `dom-results.json`, `tabs-regression-results.json`, `owned-results.json`,
`owned-dom-results.json` and `backend-hashes.json`. Initial probe failures came
from incomplete mocks, a newline-sensitive source check, fixture boolean binding
and Windows/WSL forwarding readiness; final runs above passed after correcting
the external probes. No backend patch was needed.

## Limits

Real-browser width, focus, keyboard, Back/reload and network-fault acceptance,
independent review and gameplay consumption remain unverified. The authorized
Codex fallback was used while the UI worker was quota-limited. No provider,
game/rig, worker, migration, production deployment or merge occurred. This is
source and isolated API/UI-composition evidence, not whole-port acceptance.

Base: draft #218, `3ef84032d20f431bded10a7fae8f7a4c3944ad58`.
Fetched target: `3a810f24c20d745774271be85e75f4a095bc5e44`.

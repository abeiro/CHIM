# NPC Favorite guard

The pinned donor favorite handler supports an explicit 0/1 choice or an implicit
toggle, without a reviewed-value guard. Its card and modal controls call that
handler even for locked NPCs. The guarded write was delivered first; the separate
card-control follow-up below is now implemented without claiming full NPC parity.

## Native operation

`NpcFavorite` accepts a canonical positive character ID and exactly two booleans,
favorite and expected. `NpcFavoriteDAO` performs one conditional UPDATE on
`core_npc.npc_favorite`; comparison and mutation share that statement. No full
record is submitted. A matching unchanged choice does not rewrite the row.
Missing NPCs return 404, stale/nonbinary flags 409, and malformed values 400.
The explicit operation avoids an automatic server toggle or retry changing the
flag twice. Native integer flags remain integer 0/1 in the response.

The guard checks current value, not a whole-record revision. Generic NPC writers
are unchanged, and a write after this operation commits can still change the
flag. The DAO rejects caller transactions rather than report an uncommitted
write as completed. Only this column changes; locks, assignments, biographies,
history, registration and worker behavior remain owned by their existing paths.
Locked NPCs can be favorited, matching the donor. No schema change is needed.

PATCH `/edit/npc/{id}/favorite` accepts no query options or child paths and
returns no-store. Unknown failures log a fixed marker/class and return a generic
error. The existing editing API access boundary is preserved. UI integration
must lock duplicate actions, never retry an unknown result automatically, and
refresh before resolving a stale expected value.

## Evidence

Controller artifacts: `artifacts/chevo-web-npc-favorite-guard` in CHIM.

- 32 PostgreSQL/SQLite checks cover both directions, no-op without row rewrite,
  stale/missing/nonbinary flags, IDs/body types/unknown fields, locked NPCs,
  caller-transaction preservation and unrelated fields. Two independently
  connected live child processes competing from the same expected flag produce
  exactly one success and one 409. A third child is observed waiting on an actual
  competing row lock, then refuses after that writer commits, preserving its
  concurrent biography edit. Fixture changes are restored and schema dropped;
  shared public NPCs are unchanged.
- 34 HTTP checks use a short-lived port 55984 server with child-only PGOPTIONS
  selecting a fresh owned schema. A unique fixture GET proves that scope before
  any PATCH. Root/nested mounts pass successful writes/reversals, no-op, stale
  refusal, no-store, malformed bodies/IDs, missing NPC, query/path refusal and
  wrong methods. Full owned rows are restored, shared rows unchanged, server
  stopped and schema dropped. The shared port 55983 fixture is not written.
- Four changed PHP files lint clean. The existing EntityEditor suite passes
  19 tests/378 assertions; results are recorded alongside the probes. No repository test file/dependency is added.

Real-browser interaction and independent review remain open. This is
not a gameplay, production deployment or merge claim. The browser URL-policy
gate and authorized Codex fallback for Claude quota remain unchanged.

## Card control follow-up

The star is a native button beside, never inside, the existing card link. Its
pressed state and accessible label reflect the last verified flag. A per-NPC
pending/error guard blocks duplicate activation; aria-disabled keeps a blocked
action focusable with its status description. Invalid/nonbinary data disables
the action without normalization. Read-only metadata retains passive indicators.
No whole NPC record or other field enters the request.

Only a response with the exact character ID, desired integer flag and changed:true
updates the card. A stale/missing refusal or unknown/malformed result leaves the
displayed flag unchanged and blocks further favorite writes for that NPC until
full document reload. Other NPCs remain usable. A confirmed reply for a replaced
list cannot paint its old flag or steal focus in a new view; it requires reload
before another favorite change there. Disposal ignores late replies.

Confirmed changes update in place, matching the donor's card behavior. They do
not replace unapplied search/profile choices or silently reorder/discard a card.
Status tells the user to Reload NPCs for fresh ordering and filter totals. That
explicit reload retains applied URL filters/search/page and sends no retry.
Generic editor field editing remains under its existing contract. The modal/
dedicated NPC editor and other card actions still have separate parity work.

Controller UI artifacts: `artifacts/chevo-web-npc-favorite-cards` in CHIM.

- 26 full-client DOM scenarios include the previous 19 list/order/filter cases,
  both favorite directions, exact typed payload, separate link/button structure,
  duplicate suppression, stale/missing/server/network/malformed replies, guarded
  navigation races, disposal, per-NPC uncertainty across reads, read-only metadata,
  unsupported data and literal labels. DOM forms/history/focus are simulated.
- Two actual DOM-to-HTTP writes use a temporary port 55984 server in a uniquely
  verified owned PostgreSQL schema. The full client marks/unmarks the real fixture
  using updated expectations. A scope check precedes every permitted write; the
  fixture is restored, all unrelated owned/shared NPC fields remain unchanged,
  the server is stopped and schema dropped. This is actual API persistence proof
  with a DOM client, not browser clicking or native-game evidence.
- Fifteen root/nested HTTP serving checks verify dependency order, exact scripts/
  styles and native card reads. PHP lint, script syntax and diff checks pass.
  No repository test file or dependency is added.

Claude quota remains unavailable; the authorized Codex fallback was used.
Independent review and real-browser star/link separation, responsive layout,
keyboard and reload acceptance remain open under the recorded URL-policy gate.
No provider call, production deployment or merge.

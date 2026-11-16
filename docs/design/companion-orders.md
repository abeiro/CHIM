# Companion orders: Follow, Wait, Sit and Release

The player asks the NPC answering a typed or spoken line to follow them, to wait at the spot
where it stands when the order is carried out, to sit down (see [Sit](#sit)), or to end CHIM's order. The NPC still answers
in its own words; the order is applied by the game, never by the server.

Code: `src/features/orders/CompanionOrders` (offer, binding, lifecycle) and
`src/features/orders/OrderQuest` (the only code that changes the order quest).
Records: `CHIM_CompanionOrders.esp`, generated at build time by
`plugin/build_companion_orders.py`. Server side: chevo `managers/ActionsManager/README.md`.

## Records

`CHIM_CompanionOrders.esp` holds five new records and overrides nothing:

| Record | Local ID | Purpose |
| --- | --- | --- |
| `CHIM_OrderMode` (GLOB) | 0x800 | 0 no order, 1 follow, 2 wait, 3 sit |
| `CHIM_OrderFollow` (PACK) | 0x801 | Follow the player while the mode is 1 |
| `CHIM_OrderWait` (PACK) | 0x802 | Stay within 64 units of alias 1 while the mode is 2 |
| `CHIM_OrderQuest` (QUST) | 0x803 | Alias 0 `OrderedActor` carries the three packages; alias 1 `WaitPoint` holds the Wait marker or the seat, with no package |
| `CHIM_OrderSit` (PACK) | 0x804 | Sit on the furniture in alias 1 while the mode is 3 |

Every package also needs the actor out of combat and out of a scene. Their procedure trees are
copied from three Skyrim.esm packages (`HowlSummonedWolfFollowPlayer`,
`DefaultHoldPositionCurrentLoc64`, and `CWFinaleEnemyLeaderSitThrone` for its SitTarget template,
with the target changed to alias 1), so the build reads the user's own Skyrim.esm and the
generated plugin is not committed. Each template must match a known SHA-256 of its record
data; any other Skyrim.esm stops the build. Before writing, the script parses the finished
plugin again and refuses it unless it holds exactly the five records and every
safety-bearing field is as expected: neutral general and interrupt flags, the "any time"
schedule, the owner quest, exactly the three conditions, the template and input count
(PKCU), the player as Follow target with distances 96 and 192, alias 1 with radius 64 as the
Wait location, no idle or topic, no script, and the alias flags and packages of both aliases.

`cmake --build <dir> --target deploy` (or the `companion_orders_plugin` target) writes the
plugin to `<build>/plugin` and copies it next to `CHIM.esp`, which stays unchanged. The same
Skyrim.esm always gives the same bytes; the script prints the SHA-256. Without Python 3 or
Skyrim.esm the plugin is not generated and orders stay unavailable. The player must enable
`CHIM_CompanionOrders.esp` in the load order.

Planned: these records will probably move into `CHIM.esp`, so CHIM ships a single plugin
instead of two. For now they stay in the generated `CHIM_CompanionOrders.esp`.

No record touches DialogueFollower, a faction, an actor base, another quest's alias or
package, or any per-NPC data.

### Trust boundary

The generated `CHIM_CompanionOrders.esp` is required unchanged; only the build checks it
completely. The split is:

- Build: the two Skyrim.esm templates must match their known SHA-256, and the finished
  plugin is parsed again and refused unless it has exactly the five records and the schema
  listed above, including the Follow target and distances, the Wait location and radius and
  both aliases' authored packages.
- Runtime (`OrderQuest::qualify()`): refuses any other plugin's override of the five records
  and checks only the fields the pinned SDK describes (listed below). It does not read the
  package data inputs (Follow target, distances, Wait location, radius) or the aliases'
  authored package lists: the pinned SDK exposes neither, and CHIM does not guess their
  offsets. The packages an alias really gives an actor are instead checked after each fill,
  from the actor's alias list, and a mismatch fails closed.

A copy of the plugin with the same name whose records were edited in place is unsupported.
Edits to the fields the runtime reads
refuse orders; edits to the fields only the build checks are not detected in game.

## When orders are available

At `kDataLoaded`, once, `OrderQuest::qualify()` requires:

- the plugin, and each of its five records coming from that plugin alone (another plugin's
  override of any of them refuses orders);
- the three packages in the exact generated shape the runtime exposes: owner quest, package type,
  zero general and interrupt flags, "any time" schedule, Skyrim.esm template and input count,
  and exactly the conditions "mode is 1 (2, 3)", "not in combat", "not in a scene", in that
  order. The Follow target, distances, Wait location and radius and the Sit target are data
  inputs the pinned SDK does not describe, so they are checked by the build only;
- exactly two aliases, each a reference alias owned by the quest, with its exact ID and flags
  (their authored package lists are checked by the build only);
- Skyrim SE 1.6.1170 (the rest of the executable file may differ, for example a copy unpacked
  with Steamless for debugging; only the two helpers below are called and checked);
- the alias fill and clear helpers at their known offsets, each matching its unwind entry,
  size and byte hash. No other runtime is supported by these qualified helpers.

The alias packages are checked where they are used: after each fill, CHIM's entry in the
actor's alias list must hold exactly three packages, the Follow, Wait and Sit packages' FormIDs
once each, all owned by the quest; the marker's (or seat's) entry must hold none.

The player update hook (the qualified 1.6.1170 `PlayerCharacter::Update` slot) must
also install. It is now installed when push-to-talk or orders need it; push-to-talk, journal,
companion comment and game call polling still run only when push-to-talk started, as before.

## One line, one order

1. `DialogueRequests::sendTo()` calls `CompanionOrders::offer()` for every typed or spoken
   line. A new line closes the previous offer and drops an order not yet applied, and takes
   a cancellation ticket. The line carries `"companion_orders": 1` only when the session is
   ready, no world change or cleanup is pending, the quest runs, the NPC is a managed
   registered NPC within listening range, and either the quest is clean and the NPC is
   eligible, or this NPC already holds CHIM's order. The offer is published only if no
   cancellation or disconnect raised the ticket meanwhile; no lock is held during game calls.
2. Eligible means: loaded with an AI process, enabled, not deleted or dead, not a commanded
   actor, not in combat or a scene, in no other quest's alias, and running no CHIM package.
   A player teammate (a follower) is the exception to the alias rule: its follower framework
   (DialogueFollower or a mod's own quest) holds an alias, and that is allowed. CHIM_OrderQuest
   has priority 100, above the follower quests, so CHIM's package wins while the order lasts;
   when the order is released the mode is 0 and the follower package runs again. Any other
   NPC another quest holds is never offered orders.
3. The server returns at most one `companion_order` (`follow`, `wait` or `release`) on the
   first line of the NPC's reply, with the line's `chain_id`, the NPC's rid and character ID.
   The server binds the offer to the exact original line text, so an extension that rewrites
   the line removes it.
4. `DialogueResults` passes an NPC reply that survived the session, reply-fence and Rechat
   checks to `CompanionOrders::takeReplyOrder()` (API worker). A reply that is not an object or
   names another chain leaves the open offer alone. A reply of the offered chain closes the
   offer, then must match it exactly, each field with its JSON type: string verb, `chain_id`
   and `owner_rid`, integer `character_id` and `speaker_character_id`, a `segment` object
   with integer `index` 0, the NPC FormID, session and the two-minute lifetime. Nothing
   there throws; any mismatch refuses the order, which is taken at most once.
5. The order is queued only when SpeakerManager accepted the line for playback. Cancel reply,
   a push-to-talk press, a new line, a disconnect or a load drop it until it is applied.
6. On the next player update the game thread checks it again (cancellation count, session,
   the exact actor handle and FormID, distance, eligibility) and applies it through
   `OrderQuest`. Each applied order gets a new generation. The cancellation count, session,
   actor and generation are checked once more right before the bind, also for an order that
   waited on a cleanup.

The network threads only write CompanionOrders' own queued data and atomics; every game
object is read and changed on the canonical player update. With no order and no cleanup, a
player update costs a few atomic reads. While an order or cleanup exists, the checks run at
most every 250 ms; no file, hash or network work happens on the update.

## What each verb does

| Order now | follow | wait | sit | release |
| --- | --- | --- | --- | --- |
| none | fill alias 0, mode 1 | fill alias 0, new marker in alias 1, mode 2 | fill alias 0, seat in alias 1, mode 3 | nothing |
| follow (this NPC) | nothing | release, then fill alias 0, new marker, mode 2 | release, then sit; follows again when it stands up | release |
| wait (this NPC) | release, then fill alias 0, mode 1 | release, then fill alias 0, new marker, mode 2 | release, then sit | release |
| sit (this NPC) | release, then fill alias 0, mode 1 | release, then fill alias 0, new marker, mode 2 | nothing | release |
| another NPC's | refused | refused | refused | refused |

A change of order is never made in place. The old order is released completely (below) and
the same NPC is bound again for the new one. When the release needs later frames (the AI has
not dropped CHIM's package yet, or the marker's cell is not attached), the new order waits as
a pending transition for at most 5 seconds; it is logged as `transition_pending` and only
`companion_order_applied` means it took effect. A pending transition is an order not yet
applied: Cancel reply, a push-to-talk press, a new line, a disconnect or a load drops it,
while the release of the old order still finishes. It goes on only if, immediately before
the bind, its cancellation ticket, session, exact actor and generation are still current, no
disconnect came, and the NPC is eligible again. Otherwise the NPC stays released and
`companion_order_refused` is logged. The same last check guards an order applied at once.
A cancellation that arrives after that check is ordered after the order and does not undo
it; a disconnect at that point still ends it, as for any order applied before the drop. No
new order and no other NPC is accepted while a transition or cleanup is pending.

Release follows the checked sequence: mode 0; clear alias 0 only while it holds the actor
recorded when CHIM filled it (FormID too), loaded, with exactly CHIM's entry, other quests'
entries left as they are; let the AI choose again; wait until the selected, current and
run-once package slots hold no CHIM package; clear alias 1; then disable and delete the
marker. An applied order is not undone by Cancel reply.

## Sit

A line offers Sit with `"seat_orders": 1` next to `"companion_orders": 1`, and the server answers
with the verb `sit`. The model never names a seat: on the player update that applies the order,
`SeatFinder` (`src/skyrim/SeatFinder`) looks for one and `SeatOrder`
(`src/features/orders/SeatOrder`) watches the order from then on.

**Finding a seat.** The loaded references within `[Seat] SearchRadius` of the player are visited
(bounded to 4096 references and 4 ms). A reference is a seat when its base is furniture, it is
enabled, loaded, in the player's worldspace (or interior cell), not a workbench, without an
excluded keyword (Skyrim's mining and wounded floor markers, plus `[Seat] ExcludeKeywords`), in no
quest alias, within `MaxHeightDifference` of the player's height, and its loaded model
(`BSFurnitureMarkerNode`) has at least one marker of animation type Sit enabled in the furniture
record. Recognising seats by their model is what makes furniture from other mods, such as
Campfire's camp seats, count. Each sitting marker is free unless another actor (the player
included) occupies it or holds a reservation on it (`ExtraReservedMarkers`); an occupant whose
marker is unknown takes one marker away. Seats with a free marker are sorted by their distance to
the player plus their height difference; the first five are kept. Every search is logged as
`seat_scan` (with a count for each refusal) and one `seat_candidate` line per seat.

**The walk.** `OrderQuest::sit()` puts the seat in alias 1 and sets the mode to 3; the Sit package
does the rest. Every 250 ms `SeatOrder` checks the walk:

- the seat was disabled, deleted or unloaded: `seat_gone`;
- no free marker is left for the NPC (someone sat down or reserved it): `seat_taken`;
- the NPC got no closer by 64 units in `NoProgressSeconds`: `no_progress`;
- the NPC stands within 128 units and has not sat down after 5 seconds: `not_seated`;
- the walk took longer than `MaxWalkSeconds`: `walk_timeout`.

Each of these (`seat_retry`) clears alias 1 (`OrderQuest::clearPoint()`, mode 0 first) and sends
the NPC to the next seat; alias 0 keeps the NPC. A seat the NPC could not reach is skipped by later
searches for 10 minutes. After `MaxAttempts` seats, or when none is left, the NPC sits on the
ground where it stands: CHIM places Skyrim's `SitCrossLeggedMarker` there, owns and deletes it like
the Wait marker (`seat_fallback_ground`). If that fails too, or `GroundFallback=0`, the NPC waits
where it stands (`seat_fallback_wait`). The NPC is never moved by teleport.

**Standing up.** Whatever happens first ends the order (`seat_end`): `DurationSeconds` (300 real
seconds) since the order was applied, the player farther than `LeaveDistance` or in another cell
while either is indoors, another order, combat, a scene, or a load. When the NPC was following
before it sat down, it follows again (alias 1 cleared, mode 1); otherwise the order is released as
usual. Once seated, the NPC may stand for a moment to talk; its package seats it again and the
order is not considered failed.

One NPC can hold an order at a time, so only one NPC sits through CHIM at a time.

## Ownership ledger

`OrderQuest` keeps a ledger of what it wrote in the current world: the actor it filled into
alias 0, the actor whose package slots it still waits on, and the marker reference it created.
Each entry stays until its removal is confirmed, also through a pending or quarantined
cleanup.

- Alias 0 is cleared only while it holds the recorded actor. If another writer put another
  reference there, nothing is cleared and orders stay unavailable until the next load.
- An actor that can no longer be resolved or read is never taken as free of CHIM packages;
  the cleanup stays pending.
- Only the marker CHIM created in this world, recorded the moment it was created (also when a
  later check or the alias fill fails), is ever disabled and deleted. Alias 1 may be cleared
  whatever it holds, but a marker without that record is never disabled or deleted.

## Ending and quarantine

- The NPC unloads, is disabled or deleted: the mode goes to 0 at once and the ledger is
  cleaned up when the NPC is loaded again. An order therefore ends when the player leaves the
  NPC behind or takes a load door before the NPC is checked again. Until then, no order is
  offered to anyone; an NPC that is never loaded again keeps orders unavailable for the rest
  of that world.
- The NPC dies, enters combat or a scene, becomes a commanded actor, or another quest puts a
  non-teammate in an alias (a teammate's aliases are taken as its follower framework's): CHIM's order ends with the mode set to 0 first, and only CHIM's
  own alias is removed. This covers only these known states; CHIM does not detect other
  packages a foreign framework may give the NPC.
- The server link drops: the order applied before the drop is released, and a pending
  transition does not go on; an order applied later is kept.
- Any failed or unconfirmed step turns the mode off and leaves the rest to the cleanup. A step
  that finds state CHIM did not write is not retried; orders stay unavailable until the next
  load.

## Saves and loads

CHIM keeps the order only in memory and never restores one. The engine still saves the quest
state, both alias fills, the mode global and the marker reference with the game, so a save
made during an order has a durable effect even though CHIM stores nothing.

- `kPreLoadGame` may arrive off the game thread, so it only raises the fences: pending offers
  and orders are dropped and every game change waits until the outcome of the load is known.
  The ledger is kept.
- `kNewGame` and a successful `kPostLoadGame` mark the world as replaced. If the message comes
  on the game thread the mode is set to 0 at once (on any runtime); the next player update
  sets it to 0 again, drops the ledger (its handles named the old world), and scrubs the saved
  aliases before any order is offered: alias 0 is cleared only for an actor that holds exactly
  CHIM's entry, once loaded; alias 1 is cleared once its marker is loaded, and that saved marker
  is never disabled or deleted. It stays in the save as an unused XMarker. This does not wait
  for the server or the session's ready handler.
- A failed `kPostLoadGame` keeps the old world: the mode goes to 0, the order and any pending
  transition end, and the ledger is cleaned up as usual while commands stay unavailable (the
  session is not ready again until a new load). This assumes the engine really kept that world,
  which was not tested.

Known gaps:

- A save made while an order was active, loaded without chim.dll or on another runtime, lets
  the saved order run again; on another runtime chim.dll only turns the mode off, and only
  when the load message comes on the game thread.
- If the saved actor or marker never loads again, or no longer exists, the scrub waits and
  orders stay unavailable for that save.
- Removing the plugin from a save that has an order leaves the engine's own handling of the
  missing records.

## Not proven

The records and the exact fill and clear calls match a fixture that was exercised on this
runtime in an unsaved session: Follow, Follow to Wait, Wait, release with the actor loaded, a
higher-priority quest taking over, and mode-off fencing while the actor was unloaded.
Cleanup after re-entry remained unqualified.
In-game testing of this code was waived for this source delivery. Not exercised and not tested
in game:

- the runtime qualification of the generated records (flags, schedule, conditions, template)
  and whether alias package entries carry the packages' own FormIDs; if not, binding fails
  closed and orders never apply;
- every change of order (release then rebind), pending transitions and their timeout;
- deleting the Wait marker (`Disable` and `SetDelete`) and clearing alias 1;
- following through load doors, combat, scenes, sleeping or fast travel;
- the scrub after a load, the failed-load cleanup, any save made during an order, and a cold
  load on another runtime;
- the generated plugin loading in game, other load orders, and other mods or follower
  frameworks using these NPCs;
- the model choosing the right action.

The Sit order (seat search, walk supervision, retries, the ground seat and the return to Follow)
has not been run in game either, and neither has the generated Sit package.

The logged `companion_order_applied` and `companion_orders_cleanup outcome=done` describe the
alias and mode state CHIM checked, not that the NPC physically follows or waits, and not that
the NPC's ordinary AI state was restored.

## Paired protocol

This client needs a chevo server that understands `companion_orders` and returns
`companion_order` (chevo `managers/ActionsManager/README.md`).

- New client, older server: the flag is ignored and no reply carries an order.
- Older client, new server: no request carries the flag, so the actions are never offered.

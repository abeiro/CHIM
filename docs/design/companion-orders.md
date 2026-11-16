# Companion orders: Follow, Wait and Release

The player asks the NPC answering a typed or spoken line to follow them, to wait at the spot
where it stands when the order is carried out, or to end CHIM's order. The NPC still answers
in its own words; the order is applied by the game, never by the server.

Code: `src/features/orders/CompanionOrders` (offer, binding, lifecycle) and
`src/features/orders/OrderQuest` (the only code that changes the order quest).
Records: inside `CHIM.esp`, generated at build time by `plugin/build_companion_orders.py`
(earlier builds shipped them as the separate `CHIM_CompanionOrders.esp`, which existing installs
keep; see [Record sets and upgrades](#record-sets-and-upgrades)). Server side: chevo
`managers/ActionsManager/README.md`.

## Records

Four new records, overriding nothing. The same records exist in two record sets with different
local IDs:

| Record | CHIM.esp | CHIM_CompanionOrders.esp (legacy) | Purpose |
| --- | --- | --- | --- |
| `CHIM_OrderMode` (GLOB) | 0x802 | 0x800 | 0 no order, 1 follow, 2 wait |
| `CHIM_OrderFollow` (PACK) | 0x803 | 0x801 | Follow the player while the mode is 1 |
| `CHIM_OrderWait` (PACK) | 0x804 | 0x802 | Stay within 64 units of alias 1 while the mode is 2 |
| `CHIM_OrderQuest` (QUST) | 0x805 | 0x803 | Alias 0 `OrderedActor` carries both packages; alias 1 `WaitPoint` holds the marker, with no package |

`CHIM.esp` keeps its own records unchanged: `CHIM_MCMQuest` (QUST 0x800) and
`CHIM_SilentVoiceType` (VTYP 0x801). It stays a light (ESL-flagged) plugin with Skyrim.esm as
its only master; the order records take the next free light IDs, 0x802 to 0x805, and the header's
next object ID becomes 0x806. Anyone editing the base `plugin/CHIM.esp` in a plugin editor must
not use 0x802 to 0x805: the build refuses a base that already uses them or whose next
object ID is above 0x802, and the IDs cannot move later without breaking saves.

Both packages also need the actor out of combat and out of a scene. Their procedure trees are
copied from two Skyrim.esm packages (`HowlSummonedWolfFollowPlayer`,
`DefaultHoldPositionCurrentLoc64`), so the build reads the user's own Skyrim.esm and the
generated plugin is not committed. Each template must match a known SHA-256 of its record
data; any other Skyrim.esm stops the build. Before writing, the script parses the finished
plugin again and refuses it unless it holds exactly the expected records and every
safety-bearing field is as expected: neutral general and interrupt flags, the "any time"
schedule, the owner quest, exactly the three conditions, the template and input count
(PKCU), the player as Follow target with distances 96 and 192, alias 1 with radius 64 as the
Wait location, no idle or topic, no script, and the alias flags and packages of both aliases.

For `CHIM.esp` (`--base`) it also refuses the result unless:

- the base is a light plugin whose header count matches its records and groups, has no GLOB or
  PACK group yet, and uses none of 0x802 to 0x805 (next object ID at most 0x802);
- every base record is present byte for byte, in its original group and order, and every base
  group keeps its header apart from its size;
- the header differs from the base only in the HEDR record count (+6: four records and the new
  GLOB and PACK groups) and next object ID (0x806);
- the added records are exactly the bytes the script generates for the CHIM.esp IDs. The order
  quest goes into the existing QUST group; groups are GLOB, QUST, PACK, VTYP, the game's order.

The base file is only read; the script refuses to write over it. `--legacy` writes
`CHIM_CompanionOrders.esp` exactly as before (same bytes for the same Skyrim.esm), so it can be
checked against an earlier build; the build and deploy no longer use it.

`cmake --build <dir> --target deploy` (or the `companion_orders_plugin` target) writes
`<build>/plugin/CHIM.esp` from the base the deploy step would otherwise ship (`Data/`, which is
copied last and so wins, then the repository root, then `plugin/`) and packages it as `CHIM.esp`. The same inputs always give the same
bytes; the script prints the SHA-256. When this configure can generate it, a missing generated
file, or one without `CHIM_OrderQuest`, stops the deploy; the base `CHIM.esp` is never shipped in
its place. These checks run before the deploy clears, creates or copies anything, so a stopped
deploy leaves the destination (including the build-tree deploy folder) unchanged.

Fallback without Python 3, Skyrim.esm or a base `CHIM.esp`: configure and deploy print a CMake
warning and the deploy ships the base `CHIM.esp` (MCM quest and voice type only). Orders are then
unavailable (`companion_orders_unavailable reason=records_missing`) unless the legacy plugin is
installed. The fallback is only for folders that do not already have the order records: when the
destination `CHIM.esp` contains `CHIM_OrderQuest` and the base would not, the deploy stops before
changing anything, because the base copy would remove 0x802 to 0x805 from saves that use them. No
file there is replaced or removed, including `CHIM_CompanionOrders.esp`. Configure with Python 3
and Skyrim.esm so `CHIM.esp` is generated, or deploy to another folder.

No record touches DialogueFollower, a faction, an actor base, another quest's alias or
package, or any per-NPC data.

### Record sets and upgrades

`OrderQuest::qualify()` selects exactly one record set before reading any record:

- `CHIM_CompanionOrders.esp` loaded (as a full or light plugin): the legacy set, 0x800 to 0x803
  in that plugin. The order records inside `CHIM.esp` stay dormant: never started, read or
  written; their mode global stays 0, so their packages cannot run.
- Otherwise: the set in `CHIM.esp`, 0x802 to 0x805.

A selected set that is missing or fails any check leaves orders unavailable for the session. It
never falls through to the other set, so a broken legacy install is not silently replaced by
records with different ownership. The log line names the set: `record_set=legacy` or
`record_set=consolidated`. Every later check (onlyFrom, package shape, aliases, executable and
helper fingerprints, the alias entries after each fill, the save/load scrub and release) is the
same for both sets and reads only the selected records.

Upgrading an existing install:

1. Keep `CHIM_CompanionOrders.esp` installed and enabled. Saves made with it name its records,
   including any quest alias fill, mode value and Wait marker; CHIM never remaps those saves.
2. Install the new `CHIM.esp` over the old one. Its own records keep their IDs, so saves that
   use the MCM quest or the silent voice type are unaffected. Deploying into an existing mod
   folder replaces `CHIM.esp` by content and never removes `CHIM_CompanionOrders.esp`.
3. While both are loaded, chim.dll uses only the legacy set.

New installs get `CHIM.esp` only and use the set in it. Do not add the legacy plugin to an
install that never had it, and do not remove it from one that has it.

### Trust boundary

The generated plugin is required unchanged; only the build checks it completely. The split is:

- Build: the two Skyrim.esm templates must match their known SHA-256, and the finished
  plugin is parsed again and refused unless it has exactly the four order records (plus the
  preserved base records, for `CHIM.esp`) and the schema listed above, including the Follow
  target and distances, the Wait location and radius and both aliases' authored packages.
- Runtime (`OrderQuest::qualify()`): refuses any other plugin's override of the four records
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

- the plugin of the selected record set, and each of its four order records coming from that
  plugin alone (another plugin's override of any of them refuses orders);
- both packages in the exact generated shape the runtime exposes: owner quest, package type,
  zero general and interrupt flags, "any time" schedule, Skyrim.esm template and input count,
  and exactly the conditions "mode is 1 (or 2)", "not in combat", "not in a scene", in that
  order. The Follow target, distances, Wait location and radius are data inputs the pinned SDK
  does not describe, so they are checked by the build only;
- exactly two aliases, each a reference alias owned by the quest, with its exact ID and flags
  (their authored package lists are checked by the build only);
- Skyrim SE 1.6.1170 whose executable file has the exact SHA-256 the helpers were checked on;
- the alias fill and clear helpers at their known offsets, each matching its unwind entry,
  size and byte hash. No other runtime is supported by these qualified helpers.

The alias packages are checked where they are used: after each fill, CHIM's entry in the
actor's alias list must hold exactly two packages, one with the Follow package's FormID and
one with the Wait package's, both owned by the quest; the marker's entry must hold none.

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
2. Eligible means: loaded with an AI process, enabled, not deleted or dead, not a teammate or
   commanded actor, not in combat or a scene, in no quest alias at all, and running no CHIM
   package. A vanilla follower, or any NPC another quest holds, is never offered orders.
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

| Order now | follow | wait | release |
| --- | --- | --- | --- |
| none | fill alias 0, mode 1 | fill alias 0, new marker in alias 1, mode 2 | nothing |
| follow (this NPC) | nothing | release, then fill alias 0, new marker, mode 2 | release |
| wait (this NPC) | release, then fill alias 0, mode 1 | release, then fill alias 0, new marker, mode 2 | release |
| another NPC's | refused | refused | refused |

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
- The NPC dies, enters combat or a scene, becomes a teammate or commanded actor, or another
  quest puts it in an alias: CHIM's order ends with the mode set to 0 first, and only CHIM's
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
  missing records. This includes removing `CHIM_CompanionOrders.esp` after the upgrade.
- The record set not selected is never touched. A save made with CHIM.esp's set active and then
  loaded with the legacy plugin added keeps any saved order of CHIM.esp's set as the engine
  stored it; chim.dll neither turns its mode off nor scrubs its aliases.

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
- the consolidated `CHIM.esp` loading in game (light-plugin IDs 0x802 to 0x805), the record-set
  selection with the legacy plugin present, absent or both loaded, and any existing save after
  the upgrade. Native and in-game checks were not run for this change;
- the model choosing the right action.

The logged `companion_order_applied` and `companion_orders_cleanup outcome=done` describe the
alias and mode state CHIM checked, not that the NPC physically follows or waits, and not that
the NPC's ordinary AI state was restored.

## Paired protocol

This client needs a chevo server that understands `companion_orders` and returns
`companion_order` (chevo `managers/ActionsManager/README.md`).

- New client, older server: the flag is ignored and no reply carries an order.
- Older client, new server: no request carries the flag, so the actions are never offered.

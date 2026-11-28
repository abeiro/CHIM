# NPC schedule quest

Status: records are generated with the companion-order plugin. The native clock, apply, status
and release calls are registered and stay dormant until `CHIM.esp` qualifies. The player update
ends a Stay whose time has passed without a server call. Nothing here has been run in game. No
server calls these methods. The reset key does not release a schedule task.

## Records

`plugin/build_companion_orders.py` appends one quest after every record it already writes. The
last of those is the final order Sleep package at local ID `0x879`. The schedule IDs do not move
any older FormID:

| ID | Record | Type | What is checked before the plugin is written |
| --- | --- | --- | --- |
| 0x87A | `CHIM_ScheduleMode1` | GLOB | Float, value 0. 0 off, 1 travel, 2 stay. |
| 0x87B | `CHIM_ScheduleQuest1` | QUST | Priority 99. Alias 0 `ScheduleActor` (flags `0x40002`) lists Travel then Stay. Alias 1 `ScheduleTarget` (flags `0x2`) has no package. |
| 0x87C | `CHIM_ScheduleTravel1` | PACK | Travel template `0x16FAA`, 3 inputs, location alias 1 radius 0, no target selector, owned by this quest, mode 1, not in combat, not in a scene. |
| 0x87D | `CHIM_ScheduleStay1` | PACK | Sandbox template `0x1C254`, 12 inputs, location alias 1 radius 512, no target selector, owned by this quest, mode 2, not in combat, not in a scene. |

The header's next object ID is `0x87E`. Legacy `CHIM_CompanionOrders.esp` does not contain this quest.
`chim.dll` still checks owner, template, input count, conditions, alias names and flags. It cannot
read the location input through the pinned SDK, so a plugin that skips the generator can pass the
runtime check with a wrong radius. The generator refuses that plugin before it is written.

## Calls

All four run on the game thread and require the ready load's `playthrough_id` and `session_id`.

| Method | Extra params | Result |
| --- | --- | --- |
| `schedule.clock.get` | none | `{gamets}` from `SaveState::exactGamets()`. No actor is moved. |
| `schedule.task.apply` | `operation_token`, `actor {plugin, refid}`, `target {plugin, refid}`, `mode` (`travel` or `stay`), `until_gamets` | Fills the one slot. `until_gamets` is null for travel. For stay it is an integer after the current gamets and at most two game days ahead (`20,000,000`). |
| `schedule.task.status` | `operation_token` | The observed state. |
| `schedule.task.release` | `operation_token` | Empties the slot only for the owning token. |

The target must be an enabled, persistent, placed XMarker (`0x3B`) or XMarkerHeading (`0x34`) with
a parent cell. `refid` must be exactly the resolved form's local id. A longer hex value is not
accepted when lookup would keep only the low 24 bits, or the low 12 for a light plugin, and bind
a different record. The actor must be a placed NPC that is not the player, dead, disabled, commanded,
an active follower, already held by a companion order or Background Life alias, or already in
another quest's alias.

`stay_complete` is stored when the Stay ends, and later calls report that stored value. It becomes
true only when the NPC is first seen on the Stay package at its marker before the deadline and
within 2000 gamets of apply (about seventeen game seconds). The worker must first observe arrival with Travel and release that operation. Then it applies Stay
at the scheduled activity start, when the NPC should already be at the marker. From that first sample to the deadline every subsequent sample must
still see the NPC on the Stay package at the marker. A lost observation, backwards game clock,
or gap greater than 2000 gamets permanently disqualifies that operation. The NPC cannot earn
credit by returning before the deadline. A missing marker or unavailable game clock releases
the task without credit. A wait or sleep that jumps across the deadline releases the NPC and
reports `expired`. `stayed` is reported only with stored completion. While the watch is still
running, `state` is `staying` or `unobserved`. Travel still reports `arrived` only when its own
package is current, the NPC's 3D is loaded, and the NPC is within 256 units in the same area.
That arrival is not a Stay.

The player update clears the Stay at `until_gamets` whether or not `stay_complete` is true, so a
missed server does not leave the NPC sandboxing. The same update drops an actor a companion order
or another quest has taken. A new game or a successful load still clears a saved fill; a failed
load changes nothing.

The same token with the same actor, marker, mode and `until_gamets` answers `unchanged: true` and
the stored `stay_complete`. Any difference is `token_conflict`. Another token gets `slot_held`
until release. A token whose task ended is remembered for 10 minutes of real time, up to 32
entries. A later apply does not fill the slot. It answers `token_retired: true` with that token's
stored `stay_complete`. Status and release of the ended token answer the same stored value.

## Who wins

An admitted companion order, an admitted own-follower Follow, or a recruit that has joined the
stock follower faction releases this slot and does not touch the other system's package. A refused
order does not. The schedule quest priority is 99, below an order quest. Alias packages are chosen
by list order, not by that priority, so apply does not move this alias ahead of a quest that
already holds the actor, and such an actor is refused with `in_other_quest_alias`. Background Life
already treats any other `CHIM.esp` alias as `has_order`, so it does not drive an NPC this slot
holds. `OrderQuest` does not count this quest as foreign, so the NPC can still be offered an order.

On a new game or a successful load the mode is set to 0 and a saved alias fill is cleared before
another apply. A failed load changes nothing. The owner and the ended-token list are not saved.

## Replaced connection

`schedule.clock.get`, `schedule.task.apply`, `schedule.task.status` and `schedule.task.release`
are bound tasks. The dispatcher keeps the connection the call arrived on and skips the handler
before it runs when that connection has been replaced. The JSON fields, the save and load checks,
and the player update are unchanged.

A missing server while the slot holds Travel is a separate gap. The player update returns before
any Travel deadline, and disconnect does not clear the slot. No lease is added in this slice. A
Stay still ends at `until_gamets` on that same update.

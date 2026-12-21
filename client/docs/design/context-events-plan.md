# Plan: more context events for the CHIM server

Status: group 1 implemented 2026-10-28 in `features/context/ActionEvents` (builds; not tested in game). Proposal written 2026-10-28. Source: the old plugin's `Plugin.cpp` (`C:\WorkSpace\HerikaAI\CHIM\CHIM\Plugin`),
which listens to 30 game events and sends them as text lines (`death|ts|gamets|...`). The new plugin
sends them as `POST /api/v1/context/event` with the ContextManager contract.

**Server check (2026-10-28, CHIM `managers/ContextManager/`):** `action` is free text (no list); only
`payload.action` is validated, the rest of the payload is stored as is and returned raw in `recent_events`
for the PromptManager, so `description` and other fields are still worth sending. `npc.action` needs a
`characters_present` entry with role `actor`; `player.action` needs no role. Roles must match
`^[a-z][a-z_]{0,31}$`. The game may not send `dialogue` or `location_id`. Nothing in the plan below needs
a server change except group 3.

**Witnesses (2026-11-10):** every `npc.action` / `player.action` also lists, with role `present`, the
managed-kind NPCs alive, loaded and within `[Context] ListenDistance` of the player
(`ContextEvents::witnesses()`; since 2026-12-19 measured from the speaker or actor, in the same place,
at half the distance without a line of sight, nearest first), so NPCs that saw an action have it in their context, not only the party.
Since 2026-11-17 `menu_dialogue` and `ambient_dialogue` list the same witnesses (`ContextEvents::sendSpoken`):
the server lets an NPC hear a spoken line only when it is in `characters_present`, never through the party,
so a follower standing by while the player talked to another NPC never had that conversation in its context.
The scan is reused for one second within a load, because a fight sends several events a second. The
dialogue request's `actors.nearby` adds, with player input only, the other loaded actors within
`[Context] NearbyDistance` (default 8192; creatures, unmanaged kinds, the dead, managed NPCs out of
listening range) with `dead`, `hostile`, `in_combat` and `far` (beyond `ListenDistance`, out of earshot),
so a line can name them.

**Witnessed crimes (2026-12-02, `features/context/CrimeEvents`):** the game's tracked statistics `Murders`,
`Assaults`, `Items Stolen` and `Pockets Picked` each become one `player.action` with payload
`{"action": "crime", "kind": "murder"|"assault"|"theft"|"pickpocket", "bounty_delta", "crime_faction"}` (plus
`crime_faction_rid`, `victim_witnessed` and `description`). CHIM seeds the assault, murder and theft counts on load and
rechecks after player hits, kills and inventory gains respectively. Tracked notifications share the same
reads. Only increases count. A successful pickpocket supersedes theft for that activation. A nonviolent
bounty increase across the victim's pickpocket menu without a success marks a caught attempt (`attempt: true`).
For a player kill, CHIM keeps the detection sample from death and rechecks Murders up to ten times
at half-second intervals during play. A kill alone never confirms a murder. In the test profile,
crime_knowledge logs show which actors know about each native record for comparison. No record
is assumed to belong to the latest incident. Other crimes sample detection on confirmation:
managed-kind NPCs alive, loaded and within `ListenDistance` whose `RequestDetectionLevel` of the player is
above zero, listed with role `witness`. A crime nobody detected is not sent. The event waits 1.5 seconds so
the reported bounty is in: the victim is the actor the player last killed (murder) or hit (assault), the
actor whose pocket was opened (pickpocket), or the nearest loaded owner of what the player last activated
(theft; NPC owner by base, faction owner by membership, the cell's owner when the object has none). The
victim is listed once as `target`; `victim_witnessed` says whether it detected the player too, and a crime
only the victim saw is still sent. For assault, CHIM compares the hold's violent bounty at impact
with the last player update. If the charge is already present, CHIM saves that increase separately
so a later murder has its own delta. Otherwise `bounty_delta` is the rise since the last activation,
the first hit of a fight, or the previous crime. `crime_faction` is the editor ID, empty when the
game does not keep it. Repeated thefts or pickpockets from the same victim within 30 seconds are one event.
Murders are also sent as `killed`.

## Already sent

| Event | Game source |
|---|---|
| `location` | `TESActorLocationChangeEvent` (player) |
| `ambient_dialogue` | `TESTopicInfoEvent` + `SubtitleManager` |
| `menu_dialogue` | `TESTopicInfoEvent` + `MenuTopicManager` |
| `npc.action` / `player.action`: `draw_weapon`, `sheathe_weapon` | SKSE `ActionEvent` |
| `npc.action`: `items_transferred`, `equipment_changed` (follower exchange, player InventoryMenu, gift to any NPC, barter and confirmed purchase) | `ContainerMenu` patches + `GiftMenu` + `BarterMenu` + `TESContainerChangedEvent` + `TESEquipEvent` (features/context/ItemEvents) |

Follower exchange facts (ItemEvents, ContainerMenuPatch) follow only a ContainerMenu in NPC mode whose
partner is a loaded, living player teammate, and only on SkyrimSE 1.6.1170.0 after exact byte checks;
anything else sends nothing. The partner is checked again at every transfer and at the close. Each give
and take run is its own fact, in order and never netted (two potions given and one taken back are two
facts). Worn equipment of the player and the follower is compared between the first transfer and the
close, and an actor's change is sent only when the equip events that arrived inside the exchange's own
transfer calls explain exactly that difference; otherwise that actor's equipment is dropped and the
transfers are still sent. The follower re-equipping inside the transfer call was observed in one native
run (r5), not proven for every case. All facts are queued when the menu closes, on the game thread,
before any later dialogue request, with the party captured at the first transfer. At most 8 facts per
exchange, transfers first: transfers can use all 8 and leave no room for equipment, and once the limit is
reached every later transfer is dropped too (one warning).

The player's InventoryMenu opens off the game thread, so nothing is read then. Its window only collects
the player's equip events, which must arrive on the game thread in the same load, name no single
instance and alternate per item. At the close (game thread) the worn set is read once, and each item
whose events end opposite to how they began is sent when the worn set confirms it; equip then undo is
left out, and any mismatch drops the whole window. Its party is read at the close.

What the player gives in the GiftMenu is sent as `items_transferred` too, for any loaded, living NPC and
without the patches. The receiver's handle is copied when the menu opens, item moves from the player are
collected as plain FormIDs, and at the close the receiver is checked on the game thread and the moves to it
are queued. What the NPC then wears is not followed, nor is a GiftMenu where the player receives. Each close
logs `item_gift_closed` with the number of facts. Not verified in game. A held item the NPC took
(`take_held_item`) is sent the same way and logs `item_given_reported`.

A trade with a merchant in the BarterMenu is sent as `items_transferred` with `trade: true`, also without
the patches. The merchant's handle is copied when the menu opens, and every move to or from the player is
collected as plain FormIDs. At the close the merchant is checked on the game thread, and only moves with
the merchant or with the merchant container of one of its vendor factions are kept. They become up to three
kinds of fact, in this order: what the player sold (`give`), what the player bought (`take`), and the gold
that changed hands, added up to one amount (`give` when the player paid, `take` when the player received).
The server writes "sold", "bought", "paid" and "received" for them. Each close logs `item_barter_closed`.
A completed confirmed purchase (`ConfirmedTrading`) sends the same facts and logs `item_purchase_reported`;
a completed confirmed gold payment is sent like a gift (`item_given_reported`). Not verified in game.

Not covered: equipment changed in an exchange before its first transfer or in an exchange without a
transfer, changes after a menu closed, hotkey or Favorites equipment, an InventoryMenu change without an
equip event, a second worn copy of the same item (which drops that actor's equipment), barter,
pickpocket and loot menus.

## Group 1: easy, no server change

They fit `npc.action` / `player.action` (the `action` is free text, the payload is stored as is). Each
is one `listen<>()` line in `GameEvents` plus a short handler in `ContextEvents`, filtered to managed NPCs
and the player, like the weapon events.

| Action | Old type | Game source | Characters / payload | Notes |
|---|---|---|---|---|
| `died`, `killed` | `death`, `playerdied` | `TESDeathEvent` | victim `target`, killer `actor`; `description` "X has killed Y" | Only `dead == false` (moment of death), as before. |
| `combat_start`, `combat_end` | `combatend` | `TESCombatEvent` | actor + target (`combatTarget`) | Old code only sent the end; start is useful for "who attacked whom". Throttle per actor. |
| `bleedout` | `bleedout` | `TESEnterBleedoutEvent` | actor | |
| `sleep_start` | `goodnight` | `TESSleepStartEvent` | player | Waking up is the `time.skip` below. |
| `cast_spell` | `npcspellcast` | `TESSpellCastEvent` | caster `actor`; payload `spell`, `spell_rid` | Throttle: combat mages cast every second. |
| `shout` | `shout` | SKSE `ActionEvent` `kVoiceFire` (already listened) | actor; payload `shout` | One more case in the existing sink. |
| `use_furniture`, `leave_furniture` | (furniture) | `TESFurnitureEvent` | actor; payload `furniture` name, `kind` (chair, bed, workbench...) | The contract's own example action. |
| `lockpick` | `lockpicked` | `TESTrackedStatsEvent` `Locks Picked` | player; payload `owned`; the comment's details add `target` (the lockpicking menu's target name) | Replaces the planned `unlock` from `TESLockChangedEvent`: the statistic counts only a successful pick, never a key. |
| `dragon_soul` | `rpg_soul` | `TESTrackedStatsEvent` `Dragon Souls Collected` | player | Also a game event comment (companion-comments.md). |
| `read_book` | `book` | Book menu opening (`MenuOpenCloseEvent`) | player; payload `title`, `book_rid`, `read_from` (`world` or `inventory`) | Sent as `POST /api/v1/books/read` with the text (features/books/BookReads); the server stores the book and records this event itself. |
| `mount`, `dismount` | `infoaction` | `TESActivateEvent` | player; payload `mount_name`, `mount_rid` | The player activating a mount: mounting when not on one, dismounting otherwise. Old wording ("The party rides now"). |
| `pull_lever` | (none) | `TESActivateEvent` | actor (player or tracked NPC); payload `lever_kind` (`lever` or `pull_chain`), `lever_name`, `lever_rid` | An activator whose model path holds `lever` or `pullchain` (same in every game language). Same actor and lever within 3 s count once. Whether the gate opened or closed is not known, so the text only says "pulls the Lever". |
| `rotate_pillar`, `use_claw_door`, `pray_shrine`, `standing_stone`, `press_button` | (none) | `TESActivateEvent` | actor (player or tracked NPC); payload `object_rid`, `object_name` | Same model-path check as levers, read from the vanilla records: `puzzlepillar` (Nordic and Sky Haven puzzle pillars), `puzzledoorkeyhole` (claw doors), `\shrines\` (Divine shrines), `powershrines\` or `standingstone` (standing stones), `dwebutton` or `impbutton`. Which symbol a pillar shows lives in its script, so the text only says it turned. Repeats: pillar 1 s, shrine and stone 30 s, others 3 s. Pressure plates are stepped on, never activated, so they are not seen. |
| `unlock_with_key` | (none) | `TESLockChangedEvent` | player; payload `object_rid`, `object_name`, `key_name` | A lock that opens within 600 units of the player, while the lockpicking menu is closed, whose key the player carries. Picked locks stay `lockpick`. |
| `location_discovered` | (none) | `LocationDiscovery::Event` | player; payload `place` | The map marker's name. |
| `spell_learned`, `disease_contracted` | (none) | `SpellsLearned::Event` and `TESMagicEffectApplyEvent` on the player | player; payload `spell`/`spell_rid` or `disease`/`disease_rid` | The player's added spells are compared with the last reading of the same load; the first reading after a load is only remembered. New spells and powers are `spell_learned`, new diseases `disease_contracted`; abilities are left out. |
| `soul_trapped` | (none) | `SoulsTrapped::Event` | player; the victim as `target` | |
| `craft_items` | (none) | `ItemCrafted::Event` | player; payload `items` (`item_name`, `count`), `station` | Counted per station and sent once when the player leaves it, so ten daggers are one event. At most 8 different items are listed. |
| `skill_increase` | (none) | `SkillIncrease::Event` | player; payload `skill`, `level` | Only every 5th level. |
| `consume_item` | (none) | `TESEquipEvent` of an alchemy item by the player | player; payload `item_name`, `item_rid`, `kind` (`food`, `potion` or `poison`) | The same item within 30 s counts once. |
| `harvest` | (none) | `TESHarvestedEvent::ItemHarvested` | player; payload `item_name`, `item_rid` | The same produce within 30 s counts once. |
| `persuade`, `intimidate`, `bribe` | (none) | `TESTrackedStatsEvent` `Persuasions`, `Intimidations`, `Bribes` | player; the dialogue speaker as `target` | Pickpocketing is already reported by CrimeEvents. |
| `jailed`, `jail_escape` | (none) | `TESTrackedStatsEvent` `Times Jailed`, `Jail Escapes` | player | |
| `fast_travel` | (none) | `TESFastTravelEndEvent` | player; payload `hours` | The `location` event that follows says where. |
| `transform` | `switchrace` | `TESSwitchRaceCompleteEvent` | actor; payload `race` | Werewolf, vampire lord. |

### Small gameplay events (`DetailEvents`)

From `pull_lever` to `jailed` above, the rows are sent by `features/context/DetailEvents`, not `ActionEvents`. The
server's global `context.detail_events.*` settings (Config Hub, Context & Memory, card "Small gameplay events") switch
them all off with `context.detail_events.enabled`, or one by one: `pull_lever`, `rotate_pillar`, `use_claw_door`,
`pray_shrine`, `standing_stone`, `press_button`, `unlock_with_key`, `location_discovered`, `spell_learned`,
`disease_contracted`, `soul_trapped`, `craft_items`, `skill_increase`, `consume_item`, `harvest`, `speech` (persuade,
intimidate, bribe), `jail` (jailed, jail_escape) and `furniture` (`use_furniture`, `leave_furniture`, still sent by
`ActionEvents`; crafting is told either way). `skill_step`, `consume_repeat_seconds` and
`harvest_repeat_seconds` replace the fixed 5 levels and 30 s windows. The game reads them once per load from
`GET /api/v1/context/detail-events` (`{"type":"context.detail_events","enabled":…,"events":{…},…}`); an answer of
the wrong shape, an old server or no answer yet leaves every event on with the defaults. A switched-off event is
never sent.

### Time skips (`time.skip`)

Waiting and sleeping make game time jump, so the plugin sends a `time.skip` event (its own event type,
not a `player.action`) when the wait or the sleep ends: `TESWaitStartEvent` / `TESSleepStartEvent` mark
the game time (`Calendar::GetCurrentGameTime`) and the load, and `TESWaitStopEvent` /
`TESSleepStopEvent` send the difference. Payload: `cause` (`wait` or `sleep`), `hours` (game hours, two
decimals) and `interrupted`; the player is the `actor`. No text is sent: the server writes it from the
hours ("Player waited for 5 hours.", "Player slept for 2.5 hours until woken up."), and shows it to every
NPC, not only the party, because time passes for everyone. A stop whose start was not seen in the same
load, or one under a game minute, is dropped and logged. A wait seen while the player sleeps is left to
the sleep. Fast travel stays a `player.action` with `hours`.

A completed, uninterrupted skip that actually writes `request_id` and `session_id` may also carry
root `diary_nearby` when the compatible health answer has `server.capabilities.time_skip_nearby`
as the JSON boolean `true`. The field is an observation. It does not change `party` or
`characters_present`, and it does not register an NPC or grant a diary. The server already chooses
authors: a wait uses the party for `party_wait` and anyone else in this list for `nearby_wait`; a
sleep has no party author, so an NPC writes only from this list under `nearby_sleep`. An older
server, a missing capability, `false`, `1` or `"true"` leaves the field off and the skip is sent
as before. A load epoch that has moved on still withdraws the whole queued event.

The list is read once, on the game thread, at the stop. It does not reuse the one-second witness
cache. Each entry is an object with only `rid`. At most 24 unique canonical rids, nearest first,
and the same distance keeps the lower rid. The radius is `[Context] ListenDistance`. A candidate
is a loaded, living, enabled, not-deleted actor other than the player, admitted by
`NpcRegistration::allowsDiscovery` (managed kind, or Always, and never a definite Excluded or
uncertain activation). A sleep also keeps an active follower (`PlayerFollowers::Standing::ACTIVE`)
who is not Excluded or uncertain, because that follower would otherwise have no sleep author.
Nobody is registered, mutated or granted.

Validation gates:

- Interrupted, too short, or a start from another load: no `diary_nearby`.
- No session, or the identity is not written on the body: the field is omitted. That is not an empty list.
- No `time_skip_nearby` generation: the field is omitted and the actors are not scanned.
- The high-actor list is missing or the caller is off the game thread: the field is omitted (`scan_unavailable`).
- A finished scan with nobody in range sends `diary_nearby: []`.
- More than 24 candidates, a repeated rid, or a rid that does not round-trip through `ReferenceResolver` is not sent. Only the first 24 unique canonical rids remain, each as `{"rid"}`.
- On the API worker, immediately before the POST, `ApiClient::PrepareBody` removes `diary_nearby` when the captured connection generation is no longer `timeSkipNearbyGeneration()` or the captured session no longer matches. `request_id` and `session_id` stay. The rest of the event is still sent.

## Fight and magic detail

The server words these from the fields; `description` stays a plain sentence for an older server.

**Kills.** `killed` carries `target_name` and, when known:

- `weapon`/`weapon_rid`, `spell`/`spell_rid` or `unarmed`: the killer's newest hit on the victim within 5 seconds
  (`TESHitEvent`) whose source is a weapon, spell, scroll or shout (`KillDetails`);
- `finisher`: the killer or victim was in a kill move at the death event;
- `foe`: `dragon` (keyword `ActorTypeDragon`), or `stronger` for a party kill of a victim at least 10 levels above
  the player. A fallen follower is never a foe.

The game often credits a follower's blow to the player. When the newest hit on the victim in the last 1.5 seconds was a
teammate's, the teammate is reported as the killer. The lethal hit can arrive after the death event, so a kill is read
and sent one game task later.

**Notable kills.** A `foe` kill by the player or a follower also notes the `mighty_kill` game event comment
(companion-comments.md).

**Spell targets.** `cast_spell` adds `target_name`, and the target as the `target` character when the plugin manages it.
The target is the casting hand's or voice's `desiredTarget`; for the player otherwise the actor under the crosshair.
Self and location spells name nobody. The same spell on another target is a new event.

**Reanimation.** A magic effect of the reanimate archetype (`TESMagicEffectApplyEvent`) starts a watch (`Reanimations`),
polled once a second on the player update:

| Action | When | Characters / payload |
|---|---|---|
| `reanimate` | the corpse is up with the effect on it | caster `actor`, raised `target`; `target_name`, `spell`, `duration_game_hours` when the effect ends within a real day |
| `reanimated` | the same, caster unknown | raised `actor` |
| `reanimation_end` | the effect is gone, or the body is dead again | raised `actor` |

A corpse not up within 20 seconds is forgotten. After a load, actors already reanimated are watched without being
reported again. Without the player update hook only the raising is sent.

**Return from the dead.** A tracked NPC that dies is watched (`Resurrections`, at most 32), polled every two seconds
on the player update. When two polls in a row find it alive, not commanded and without a reanimation effect, the
plugin sends `resurrected` (the NPC as `actor`, no cause, since a script, mod or console revival names nobody) and stops
watching it. A reanimated corpse stays watched until it falls again. A body found alive after more than one game hour
outside the loaded area is forgotten, so a cell reset that respawns it is not taken for a revival. A load drops every watch and watches only the NPCs near
the player that are dead in that save, so a revival is never reported twice and never from an earlier game.

## Group 2: easy in the plugin, needs a filter decision

| Action | Old type | Game source | Why it needs care |
|---|---|---|---|
| `give_item`, `take_item` | `itemtransfer`, `itemfound` | `TESContainerChangedEvent` | Follower exchanges are now sent as `items_transferred` (see above). So are gifts to any NPC, and barter and confirmed purchases with a merchant (`trade: true`). Other exchanges and theft remain open. |
| `use_object`, `mount`, `dismount` | `infoaction` | `TESActivateEvent` | Fires for every door, plant and chest. Proposal: player only, and only some object types (horses, crafting stations, shrines). Mounts, levers, puzzle pillars, claw doors, shrines, standing stones and buttons are done (see above); doors and chests stay unreported. |
| `equip` | `book`, `shout` | `TESEquipEvent` | Noisy (outfits on load). Worn changes in the player's InventoryMenu and in follower exchanges are now sent as `equipment_changed` (see above). Hotkeys, Favorites and spells remain open. |
| `hit` | (none sent) | `TESHitEvent` | Many per second in combat. Proposal: skip, combat start/end and deaths say enough. |

## Group 3: needs the server

| Event | Old type | Game source | Server change |
|---|---|---|---|
| `quest` (stage, objective) | `quest`, `_uquest` | `TESQuestStageEvent`, objective state sink | The contract says `quest` events are not accepted yet: needs a `quest` event type (quest rid, stage, objective text). |
| Nearby beings when the cell loads | `infonpc`, `infoloc` | `TESCellFullyLoadedEvent` | Today NPCs are registered with `npc.add`; a "who is around" snapshot would be a new event type or a `characters_present` with role `witness` on `location`. |
| Background behaviour | `backgroundaction` | `TESPackageEvent` | Needs a decision on what the server does with it (very frequent). |

## Suggested order

1. Group 1 in one change: deaths, combat, bleedout, sleep and wait, spells and shouts, furniture, lock
   picking, books, fast travel and transformations. About 12 handlers in `ContextEvents`, no new files.
2. Item transfers with the "player ↔ managed NPC" filter, after checking the event layout.
3. Quests, once the server accepts them.

## Answered questions

1. Server code: CHIM on absws, `/var/www/html/chim/managers/ContextManager/` (read by a session there).
2. Action names: free text, so lowercase `snake_case` names are fine.

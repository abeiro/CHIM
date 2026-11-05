# Plan: more context events for the CHEVO server

Status: group 1 implemented 2026-10-28 in `features/context/ActionEvents` (builds; not tested in game). Proposal written 2026-10-28. Source: the old plugin's `Plugin.cpp` (`C:\WorkSpace\HerikaAI\CHIM\CHIM\Plugin`),
which listens to 30 game events and sends them as text lines (`death|ts|gamets|...`). The new plugin
sends them as `POST /api/v1/context/event` with the ContextManager contract.

**Server check (2026-10-28, CHEVO `managers/ContextManager/`):** `action` is free text (no list); only
`payload.action` is validated, the rest of the payload is stored as is and returned raw in `recent_events`
for the PromptManager, so `description` and other fields are still worth sending. `npc.action` needs a
`characters_present` entry with role `actor`; `player.action` needs no role. Roles must match
`^[a-z][a-z_]{0,31}$`. The game may not send `dialogue` or `location_id`. Nothing in the plan below needs
a server change except group 3.

## Already sent

| Event | Game source |
|---|---|
| `location` | `TESActorLocationChangeEvent` (player) |
| `ambient_dialogue` | `TESTopicInfoEvent` + `SubtitleManager` |
| `menu_dialogue` | `TESTopicInfoEvent` + `MenuTopicManager` |
| `npc.action` / `player.action`: `draw_weapon`, `sheathe_weapon` | SKSE `ActionEvent` |

## Group 1: easy, no server change

They fit `npc.action` / `player.action` (the `action` is free text, the payload is stored as is). Each
is one `listen<>()` line in `GameEvents` plus a short handler in `ContextEvents`, filtered to managed NPCs
and the player, like the weapon events.

| Action | Old type | Game source | Characters / payload | Notes |
|---|---|---|---|---|
| `died`, `killed` | `death`, `playerdied` | `TESDeathEvent` | victim `target`, killer `actor`; `description` "X has killed Y" | Only `dead == false` (moment of death), as before. |
| `combat_start`, `combat_end` | `combatend` | `TESCombatEvent` | actor + target (`combatTarget`) | Old code only sent the end; start is useful for "who attacked whom". Throttle per actor. |
| `bleedout` | `bleedout` | `TESEnterBleedoutEvent` | actor | |
| `sleep_start`, `wake_up` | `goodnight`, `goodmorning` | `TESSleepStartEvent` / `TESSleepStopEvent` | player; payload `hours` | |
| `wait_start`, `wait_stop` | `waitstart`, `waitstop` | `TESWaitStartEvent` / `TESWaitStopEvent` | player | |
| `cast_spell` | `npcspellcast` | `TESSpellCastEvent` | caster `actor`; payload `spell`, `spell_rid` | Throttle: combat mages cast every second. |
| `shout` | `shout` | SKSE `ActionEvent` `kVoiceFire` (already listened) | actor; payload `shout` | One more case in the existing sink. |
| `use_furniture`, `leave_furniture` | (furniture) | `TESFurnitureEvent` | actor; payload `furniture` name, `kind` (chair, bed, workbench...) | The contract's own example action. |
| `unlock` | `lockpicked` | `TESLockChangedEvent` | player; payload `target` (door or chest name), `owner` | |
| `read_book` | `book` | Book menu opening (`MenuOpenCloseEvent`) | player; payload `title`, `book_rid`, `read_from` (`world` or `inventory`) | Sent as `POST /api/v1/books/read` with the text (features/books/BookReads); the server stores the book and records this event itself. |
| `fast_travel` | (none) | `TESFastTravelEndEvent` | player; payload `hours` | The `location` event that follows says where. |
| `transform` | `switchrace` | `TESSwitchRaceCompleteEvent` | actor; payload `race` | Werewolf, vampire lord. |

## Group 2: easy in the plugin, needs a filter decision

| Action | Old type | Game source | Why it needs care |
|---|---|---|---|
| `give_item`, `take_item` | `itemtransfer`, `itemfound` | `TESContainerChangedEvent` | Very frequent (looting, crafting, trading). Proposal: only transfers between the player and a managed NPC, grouped per second. The old code used a corrected struct (`TESContainerChangedEventEx`); the layout must be checked first. |
| `use_object`, `mount`, `dismount` | `infoaction` | `TESActivateEvent` | Fires for every door, plant and chest. Proposal: player only, and only some object types (horses, crafting stations, shrines). |
| `equip` | `book`, `shout` | `TESEquipEvent` | Noisy (outfits on load). Proposal: player only, weapons and spells. |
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

1. Server code: CHEVO on absws, `/var/www/html/chevo/managers/ContextManager/` (read by a session there).
2. Action names: free text, so lowercase `snake_case` names are fine.

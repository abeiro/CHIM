# Background Life (BGL): implementation plan

Status: approved plan, 2026-11-17. Nothing is implemented yet. Working copy with
comments: https://claude.ai/artifact/SNMpZXhAHbXzsoLDGBRPKe

## Summary

BGL gives selected NPCs a life while the player is away: they think, work,
travel, trade, talk, gossip and write, and all of it lands in their context and
memory so the next conversation reflects it. The rewrite keeps the old feature
set but moves it onto chim's worker, context, memory and GameRpc foundations,
and fixes the two failures of the old system: unchecked transactions and fights
with vanilla AI packages.

Design rules:

1. **The server decides, the game executes and verifies.** The LLM proposes
   intents; the server validates them against real game state; the DLL applies
   them atomically and reports what actually happened.
2. **Nothing the LLM writes is a number we trust.** Prices, counts and produced
   goods come from game data and rule tables, never from model output.
3. **Behaviour control is explicit per NPC.** Each BGL NPC is either `observe`
   (vanilla packages, BGL only thinks and writes) or `drive` (BGL owns the
   NPC's schedule through CHIM packages).
4. **Everything follows the save timeline.** BGL rows carry `playthrough_id`
   and `gamets`, and loading a save rolls them back like every other worker
   result.
5. **Bounded cost.** Every run, NPC and hour has an LLM budget; loops are
   detected and stopped, not paid for.

## The legacy system, condensed

Source: HerikaServer.DD `service/processors/backgroundlife/` (entrypoint,
`cmd/main.php`, `cmd/main_lw.php`, `cmd/background_action_handler.php`).

| Piece | How it worked |
| --- | --- |
| Roster | NPCs added to BGL were listed in the cosave; on game start the DLL sent an activation signal for each one. Server side the flag was `core_npc_master.extended_data.background_life_enabled`. |
| Package reporting | On the DLL `packageChange` event, if a roster NPC was involved, the change was forwarded to the server as an event. |
| Coordinates | A `Track` command (Papyrus via `BackgroundCmd`) stored `metadata.last_coords`; daily for every BGL NPC, hourly for NPCs flagged `gps_track`. |
| Standard mode | Every N game hours (default 8, `chimGetBackgroundLifeTriggerHours`): inner thought, then one action from the NPC's BGL goals. Some actions queued a follow-up for the next worker run instead of waiting a full period. |
| Daily mode (`main_lw`) | Once per game day, only inner thoughts and letters. Meant for spouses and lovers. |
| Actions | `TravelTo`, `StayAtPlace` with an intent (Work, Socialize, Sleep, Guard, Relax), `ReturnHome`, `FindNPC`, `MoveTo`, `SpeakTo`, `SpreadRumors` (48 h cooldown), `BuyItems`/`SellItems`/`GiveItemTo`, `GiveGoldTo`, `SellService`, `SendLetter`, `Track`. Work could yield items or gold. StayAtPlace with intent Sleep applied a sleep package. |
| Context | Inner thoughts were recorded as events and written to `diarylog` (Auto-diary); letters were stored as diary entries (`Sent Letter`) and as memories. Hints were injected from the last 48 h (not sleeping, overworking, low gold, too many MoveTo). |
| Instruction mode | When the player met a BGL NPC, the dialogue got no raw commands; the LLM got a short instruction such as "do what you came here to do" plus context, and produced normal dialogue. |
| Companions vs detached | For spouses, followers and stewards the BGL prompt began with the last conversation with the player when it was recent, so spoken orders ("sell these gems in town") were carried out later. Detached NPCs had never met the player. |
| Guardrails | `checkLastCallsFor`: more than 6 LLM calls in 2 minutes suspended the NPC. Runs skipped when the game was paused or there was no recent activity. |
| UI | A map with BGL NPC positions and a `core_bgl_history` table: what each NPC did and why. |

### What went wrong, and why

1. **Inflated gold (the 500000 bug).** Trades parsed
   `type:target:item:count:gold` from model output. The model's gold value was
   used as is (only a zero price was corrected from `market_cache`), nobody
   checked that the buyer had the gold or the seller the item, and
   `AddItem`/`RemoveItem` were separate Papyrus calls, so a failed removal
   still credited the other side.
2. **Fights with vanilla packages, worst during waits.** BGL pushed packages
   over the NPC's own AI with no per-NPC ownership. Most failures came from
   wait events: while time is skipped the engine simulates the elapsed hours
   and applies packages in an odd way, so NPCs ended up somewhere else and the
   next run reasoned from stale coordinates.
3. **Messy coordinates and locations.** `last_coords` was a raw sample with
   weak cell and location resolution; interiors, walled cities and unmarked
   wilderness often resolved to the wrong place or none.
4. **Load timing.** Activation at load raced the server restoring NPC rows from
   the save, so the old system waited about 15 seconds blindly.
5. **Loops and cost.** Repeated MoveTo/FindNPC and socialize chains could call
   the LLM again and again; the only stop was the 6 calls in 2 minutes rule.
6. **Fragile plumbing.** Commands were strings
   (`rolecommand|BackgroundCmd@ref@Action/arg`) through ScriptProxy with no
   answer, so the server never knew whether a command ran.

## Architecture

BGL becomes a manager plus a few workers in chim, and a feature module in
CHIM. All game commands go through GameRpc (synchronous, with an answer),
never through fire-and-forget strings.

```text
CHIM DLL                          chim API + notify-server        chim server
+--------------------------+                                         +-------------------------------+
| Roster (cosave)          |                                         | BGL workers + LLM budget      |
| Package watcher          | --- events, positions (HTTP) ---------> | Validator + ledger            |
| Position tracker         |                                         | Context + memory              |
| BGL executor             | <-- rpc commands, answered ------------ | Dialogue: Instruction mode    |
|  (checks state again)    |                                         | UI: map + bgl_history         |
+--------------------------+                                         +-------------------------------+
```

| Component | Where | Responsibility |
| --- | --- | --- |
| `BglManager` | chim `managers/BglManager/` | NPC BGL settings, goals, current activity, prompt sections for BGL and Instruction mode. |
| `bgl-standard`, `bgl-daily` workers | chim `workers/` | Scheduled runs and follow-ups; follow worker rules 1 to 8 (bounded, idempotent, capture/call/publish). |
| `bgl-track` worker | chim `workers/` | Asks the game for stale positions; no LLM. |
| `BglValidator` + ledger | chim `managers/BglManager/` | Turns an LLM proposal into a checked command or a rejection with a reason. |
| Memory adapters | chim `workers/` (`MemorySourceInterface`) | Copy BGL diaries, thoughts and letters into `core_memory` via `memory-sources`. |
| `features/bgl` | CHIM `src/features/bgl/` | Roster in the cosave, package watcher, position reads, BGL quest slots and packages, atomic transfers. |
| BGL records | CHIM `CHIM.esp` (generated like the order quest) | Quest slots with Travel, Sandbox, Sleep and Find packages driven by globals and aliases. |

### Data

| Store | Holds | Timeline |
| --- | --- | --- |
| `core_npc.metadata.settings.bgl.*` | Enabled, schedule mode, control mode, relation, goals, job, home. Resolved per NPC, then profile, then global like other settings. | Restored by SaveState with the NPC row. |
| `core_npc.extended_data.bgl` | Current activity (action, intent, target, ETA), last run slot, hours per intent, suspension flag. | Restored by SaveState. |
| `core_bgl_history` | One row per proposal: action, arguments, reason, status (`proposed`, `rejected`, `executed`, `failed`), rejection reason, LLM request id, game time. | Rows after the loaded save point are deleted. |
| `bgl_task` | Follow-ups, manual runs and multi-step commitments: kind, args, `due_gamets`, attempts, state. | Same as above. |
| `core_bgl_position` | Raw position samples plus the resolved location, source and confidence. Latest per NPC plus a short trail. | Same; trail pruned by retention. |
| `bgl_ledger` | Every item and gold movement BGL caused, with before and after counts read from the game. | Same. |
| `bgl_diary` | Diary entries written by BGL NPCs. | Same. |
| `bgl_letter` | Letters: author, recipient, title, body, game time, delivery state. Not books; works in both directions. | Same. |
| Context events | `bgl.thought` (private to the NPC), `bgl.action` (what the NPC did). Package changes are position samples in `core_bgl_position` with `source = package`, not context events. | Normal context timeline. |

## Detailed design

### 1. Roster and activation

- The server is the source of truth: `bgl.enabled` lives in
  `core_npc.metadata.settings`, so it follows saves through SaveState. The DLL
  keeps a mirror in its own cosave record (`BGLR`: plugin + refid, schedule
  mode, control mode, roster revision) so it can filter package events and
  restore its quest slots on load without waiting for the server.
- **Activation waits for the server's restore, not a timer.** On load the
  server first restores NPC rows to the save point (SaveState); BGL must not
  touch them before that ends. The old system waited about 15 seconds. Now the
  DLL sends `bgl.roster` after the load handshake, and the server answers only
  once that load is applied (the same load fence the workers check through
  `captureWorkerControl()`). Until then the server answers `restoring` and the
  DLL retries with backoff; the BGL workers stay idle for the same reason.
- The server's answer is the authoritative roster; differences are fixed in the
  DLL (the server wins) and logged.
- Every roster NPC is registered and activated through `npc.add`
  (`activation: manual`), reusing NpcRegistration.
- Adding or removing an NPC: from the UI, from a dialogue action ("I want you
  to manage my shop") or by an MCP call. Each change bumps the roster revision
  and is pushed to the game with `bgl.roster.set`.

### 2. Package change reporting

- **Filter first.** `TESPackageEvent` fires very often. The sink's first step,
  before any other work, is a lookup of the actor's FormID in an in-memory hash
  set of roster NPCs, rebuilt when the roster changes and read without locks on
  the game thread. Any other actor returns at once.
- Roster events are then debounced per NPC (one report per package, at most one
  per 10 real seconds) to absorb sandbox churn.
- Each report is a position sample with `source = package` (in
  `core_bgl_position`, sent with `POST bgl/positions`) carrying the package
  FormID, procedure type, target location or reference when known, and the
  actor's raw position. It is not a context event or a history line: it feeds BGL state and the map, and only
  the last one is shown in the BGL prompt.
- In `drive` mode a package change to something other than CHIM's BGL package
  means vanilla or another mod took the NPC (combat, a quest, a scene). BGL
  marks the activity `interrupted` and does not fight it; the next run sees
  that.
- During a time skip, package events are collapsed (see 4b).

### 3. Coordinate tracking

Coordinates and locations were the weakest part of the old system, so this gets
its own resolver and tests.

- **Sources**, cheapest first: package-change samples; positions
  in requests that already list nearby actors; and an RPC `bgl.position.get`
  for a list of NPCs, used by the `bgl-track` worker. `bgl-track` asks only for
  samples older than `bgl.track.max_age_hours` (1 game hour for `drive`, 24 for
  `observe`) and never calls the LLM.
- **Raw first, resolved second.** The DLL sends what the engine reports:
  worldspace, parent cell (interior or exterior grid), x/y/z, the current
  `BGSLocation` if any, and whether the actor is loaded. It works for unloaded
  actors too (persistent references keep cell and position). The DLL never
  guesses a place name.
- **Resolution on the server** (`BglPositionResolver`, on top of
  `LocationManager`): an interior cell gives its location, else the location of
  the door that leads out of it, else the parent chain; an exterior sample
  gives the nearest location marker in that worldspace within a radius; walled
  cities use Tamriel coordinates (`uses_parent_map`). No result means
  `location_id` null: never (0, 0) and never the last known location.
- **Source and confidence on every sample** (`package`, `request`, `rpc`,
  `predicted`). Predicted positions (from an ETA) are drawn as such on the map
  and never given to the prompt as facts.
- **Sanity checks.** A sample that jumps further than the ETA allows, or
  disagrees with the package's target, is kept but flagged, and the next
  `bgl-track` pass reads it again.
- **Test fixtures.** Known hard places (Dragonsreach and other city interiors,
  Solitude, Blackreach, player homes, unmarked wilderness) are checked in
  phase 1.
- **Off-screen travel.** NPCs travel, loaded or not. The server keeps an ETA
  from map distance and a walking speed only to detect trouble: when an NPC
  cannot reach its target (no path, or no progress over 3 samples well past the
  ETA), the DLL places it at the destination marker (`bgl.arrive`), so an
  unloaded NPC is never stuck halfway forever.

### 4. Control modes: vanilla vs AI

A per-NPC setting `bgl.control` decides who owns the NPC's behaviour. This is
the fix for "the NPC is never where it should be".

| Mode | Packages | Actions allowed |
| --- | --- | --- |
| `observe` (default) | Vanilla only. BGL never adds packages. | Inner thoughts, diary, letters, rumors, abstract work and trade at the NPC's current place. No travel. |
| `drive` | CHIM BGL quest slot with Travel, Sandbox (with intent), Sleep and Find packages, at a higher priority than the NPC's own. | Everything, including travel and meeting other NPCs. |

Rules for `drive`: one BGL slot per NPC (like the companion order slots);
companion orders from the player always win over BGL; releasing BGL
(`bgl.release`) clears the slot and the NPC falls back to vanilla immediately.
Changing the mode is only applied when the NPC is not loaded or at the next
activity boundary.

### 4a. Activities, intents and needs

`StayAtPlace` keeps the old intents, and in `drive` each one maps to a real
package, so what the server believes is what the player sees. If the player
comes home while the activity is Sleep, the NPC really is in bed.

| Intent | Package in `drive` | Where |
| --- | --- | --- |
| Sleep | Sleep package on a bed the NPC owns or rented | Home or inn |
| Eat | Eat or sandbox with food | Home or inn |
| Work | Sandbox at a workplace with work furniture (forge, ore vein, desk) | Job location |
| Socialize | Sandbox at an inn or market | Inn or market |
| Relax | Sandbox at home | Home |
| Guard | Patrol or sandbox near a marker | Home or property |

**Needs (the 8/8/8 rule).** An NPC should roughly spend each game day 8 hours
sleeping, 8 working and 8 eating, socializing or relaxing. It is advice, not a
hard rule: the server counts hours per intent over the last 48 game hours and
adds hints to the prompt ("you have not slept for 30 hours"). After
`bgl.needs.max_awake_hours` (default 30) only Sleep and Eat are offered. In
`observe` mode the vanilla schedule already covers needs, so only the hints
apply.

### 4b. Time skips (wait, sleep, fast travel)

Most package problems in the old system came from waiting: the engine
simulates the skipped hours and applies packages in bulk and in odd ways.

- The DLL marks the skip window (it already sends `time.skip`). Package events
  inside it are collapsed: only the package after the skip is reported.
- No BGL command is sent and no BGL worker runs while a skip is in progress.
- After the skip, for each `drive` NPC the DLL compares the current package
  with the one its BGL slot expects and re-applies it (`EvaluatePackage`) if
  the engine dropped it. If the NPC cannot reach its target after the skip (no
  path, no progress), it is placed at its destination (`bgl.arrive`) or in its
  expected state (in bed for Sleep).
- The server treats the skip as elapsed time: one catch-up run covers it, with
  production by rules for the hours skipped.
- Phase 1 logs package events around waits of 1, 8 and 24 hours for test NPCs
  before any drive logic is written, to see exactly what the engine does.

### 5. Worker schedules

| Mode | Period | What a run does | Follow-ups |
| --- | --- | --- | --- |
| `standard` | `bgl.standard.period_hours`, default 8 game hours | Inner thought, then at most one goal action, then optional diary entry. | Yes: an action can schedule a `bgl_task` due now; the next worker pass handles it without waiting a full period. Max chain depth 3. |
| `daily` | 24 game hours | Inner thought and optionally a letter to the player. With drive control, one travel or stay action (no trade). | Only an arrival's queued run. |

- A unit is `(npc, slot)`, where the slot is `floor(gamets / period)`. A unit
  is pending when the NPC is enabled, active, alive, not in the player's
  presence, and its last finished slot is older than the current one. Running
  twice does nothing (worker rule 2).
- Game time must advance: if the newest event `gamets` has not moved since the
  last run, nothing is pending, so a paused game costs nothing.
- **Run now.** The UI has a button per NPC (and one for the whole roster) that
  fires a run at once, ignoring the period (the old
  `chimGetBackgroundLifeTriggerHours`). It creates a `bgl_task` of kind
  `manual_run`, due now. Budget, burst and loop guards still apply.
- Missed slots are not replayed one by one: after a long absence the next run
  gets one catch-up summary ("you spent the last 3 days doing X") with
  production computed by rules for the elapsed time.
- Each run follows capture, call, publish: inputs and the timeline control
  revision are captured, the LLM is called without locks, and results publish
  only if no save or load happened meanwhile.

### 6. The run prompt

In order: NPC profile and BGL goals; for `companion` NPCs the last conversation
with the player if newer than `bgl.recent_conversation_hours` (default 48),
plus standing orders extracted from it; Recollections (internally middle-term) and recalled
memories; the last inner thoughts and BGL actions; current position, location,
time of day, weather and the last package; inventory and gold as read from the
game; the allowed actions for this NPC with their cooldowns; hints from the
last 48 h (not sleeping, overworking, low gold). The model answers JSON:
`thought`, optional `diary`, optional `action {name, args, reason}`.

**Detached vs companion.** Every roster NPC gets the recent history it was
present for, the last talk with the player included (changed 2026-12-26: a
detached NPC used to get none and forgot the conversation in its thoughts).
Only `companion` NPCs (spouses, followers, stewards) read standing orders
from it. Standing orders ("sell
these gems in Whiterun") are turned into a `bgl_task` with `source = player`,
so they survive until done or cancelled instead of depending on the
conversation staying in the window.

### 7. Strict transaction validation

Every item or gold movement goes through one path: proposal, validation, atomic
execution, ledger.

1. **The model never sets numbers it cannot know.** It names an item from the
   inventory list it was given, a counterpart and a count. Prices are computed
   by the server: item base value from the game times a buy or sell factor
   (`bgl.trade.buy_factor`, `bgl.trade.sell_factor`).
2. **Server checks**: item exists in the source inventory with that count;
   buyer has the gold; counterpart is a known NPC at the same location (or a
   merchant of that location for abstract trade); per-trade cap
   (`bgl.trade.max_value`, default 1000) and per-day cap per NPC; gold
   conservation, so gold only moves between two parties and only `work` can
   create value.
3. **Production by rules, not by the model.** A job table (`bgl_job`: miner
   produces 2 to 4 iron ore per 8 h of Work at a mine; scribe produces 20 to 40
   gold) decides output; the model only chooses to work.
4. **Atomic execution in the DLL**: `bgl.transfer` carries both sides and the
   expected counts; the game thread checks them again and moves items and gold
   in one step (reusing `TradeTransfer`), or does nothing and returns why.
5. **Ledger and anomaly guard**: the before and after counts are stored in
   `bgl_ledger`. If an NPC's gold changes by more than
   `bgl.anomaly.gold_delta` in one game day, BGL suspends that NPC's trading
   and flags it in the UI.

### 8. Instruction mode (player present)

- When a BGL NPC is in a dialogue with the player, no BGL commands are offered.
  `BglManager` adds an `instruction` section to the normal dialogue prompt: the
  current activity and its reason in plain words, for example "You are on your
  way to Riverwood to sell iron ingots. Do what you came to do."
- Instruction mode works for any NPC with a current activity, not only BGL ones
  (a quest NPC can get an instruction from a plugin).
- Normal dialogue actions still apply: if the activity is selling,
  ActionsManager may offer confirmed trading, so the deal is made with the
  Yes/Cancel box.
- The BGL worker skips NPCs that the player is with (same cell or within the
  dialogue distance during the last game hour).

### 9. Inner thoughts, diaries and letters in context and memory

- Each thought is a `bgl.thought` context event of that NPC, private. It enters
  the NPC's history like a line, so when the player comes home the spouse
  remembers what they thought.
- Diaries go to `bgl_diary`. A `MemorySourceInterface` adapter copies entries
  into `core_memory` as private memories of the author.
- Letters go to `bgl_letter`, are copied into the author's diary as "Sent
  letter", and are stored as a memory shared by author and player. They are not
  books. The table works both ways, so later the player can also write letters
  to NPCs.
- In-game delivery is left for a later phase. The old system used a special
  book whose content was always pushed from the server, with the letter page
  drawn as a texture by PHP. Until then letters are readable in the UI, and the
  NPC can mention them when the player talks to it.

### 10. Guardrails and LLM budget

| Guard | Default | Effect |
| --- | --- | --- |
| Calls per run | 3 | A run stops after 3 LLM calls (thought, action, letter). |
| Follow-up depth | 3 | A chain of follow-ups stops; the rest waits for the next slot. |
| Repetition | Same action and target 3 times in 48 game hours | That action is removed from the NPC's choices until the window passes. |
| Cooldowns per action | e.g. SpreadRumors 48 h, SendLetter 24 h | Action not offered while cooling down. |
| Invalid outputs | 3 in a row | NPC suspended, shown in the UI. |
| Burst | 6 calls in 2 real minutes per NPC | NPC suspended (old rule, kept). |
| Global budget | `bgl.budget.calls_per_hour` 60, `bgl.budget.tokens_per_day` | All BGL workers go `idle` until the window resets. Counted from `core_llm_request_log` where `purpose LIKE 'worker.bgl%'`. |
| Connector | `bgl.llm_connector_id`, 0 = off | BGL has its own connector, so a cheap model can be used. |

### 11. UI

- A BGL page under `/ui/`: the roster with each NPC's modes, goals, current
  activity, last position, budget used and suspension state, all edited through
  `/api/v1/edit`, plus the Run now buttons.
- A map: the Skyrim world map with each NPC's latest position and short trail
  from `core_bgl_position`, placed with `LocationManager` map coordinates. Clicking
  an NPC opens its history.
- A `core_bgl_history` table: game time, NPC, action, arguments, reason, status and
  rejection reason, filterable by NPC and status, with a link to the LLM
  request log.

## More actions NPCs could take

All of them reuse the same validation path.

| Action | What it does | Needs `drive` | Notes |
| --- | --- | --- | --- |
| `Rest` / `Eat` / `Sleep` | Covers needs; removes the "not sleeping" hints | No (abstract) | Consumes food from inventory through the ledger. |
| `Craft` | Smith, alchemy, cooking with a recipe table and real ingredients | Yes, at a workstation | Output by rule, ingredients removed atomically. |
| `Gather` / `Hunt` | Herbs, pelts, meat near the current place | Yes | Yield by rule and location tags. |
| `Deliver` | Carry an item to another NPC (courier jobs, gifts) | Yes | Two-step task: pick up, travel, hand over. |
| `GiftPlayer` | Leave a gift at home or send it with a letter | No | Value capped; spouses and followers only. |
| `MeetPlayer` | Ask the player to meet at a place and time, then wait there | Yes | Creates a letter plus a `bgl_task` with a deadline. |
| `ReportBack` | When a standing order is done, write or tell the player the result | No | Closes the player's task with a summary and the ledger totals. |
| `Pray` / `VisitTemple` | Visit a shrine; mood and thought content | Yes | Location tags pick the temple. |
| `Train` | Practise a skill with a trainer or at a dummy | Yes | Could raise an AV within limits. |
| `ReadBook` | Read a book it owns; becomes a memory | No | Reuses BookManager. |
| `VisitFriend` / `Reconcile` | Seek someone it has a relationship with | Yes | Needs NPC-to-NPC sentiments (Sentiments Phase 2, not built). |
| `HireHelp` | Pay a mercenary or courier for a task | Yes | Gold through the ledger. |
| `PostNotice` | Put a job or bounty note on a board | No | Note placed in the location. |
| `Patrol` / `Guard` | Walk a route around home or the player's property | Yes | Intent of Sandbox or a patrol package. |
| `SeekHealer` | Go to a healer or temple when wounded or sick | Yes | Triggered by the condition snapshot. |
| `ManageProperty` | Steward: buy furniture, stock the house, pay upkeep from a budget the player set | No | Budget is a hard cap stored with the order. |

## Roadmap

Each phase is usable on its own and ends with a gate; later phases only add.

1. **Foundation (observe only).** chim: settings keys, `BglManager`,
   `core_bgl_history`, `core_bgl_position`, `BglPositionResolver`, roster API answering
   only after the load fence. CHIM: cosave roster, `bgl.roster` on load,
   filtered package watcher, `bgl.position.get` RPC, package logging around
   waits. `bgl-track` worker. *Gate: positions and locations of 5 test NPCs
   are right after save, load, fast travel and waits of 1, 8 and 24 hours,
   including the hard-place fixtures.*
2. **Inner life.** `bgl-standard` and `bgl-daily` with thoughts, diaries and
   letters (stored and shown in the UI, not delivered in game); `bgl.thought`
   in context; memory adapters; Run now; budget and burst guards. *Gate: a
   spouse left at home for 3 game days greets the player with what it thought
   and wrote, and no run happens while the game is paused.*
   *Built (2026-11-18) as one worker, `bgl-life`, for both modes, with the
   `bgl/run` and `bgl/journal` APIs and the Roleplay → Background Life UI page. See
   README.md.*
3. **Instruction mode and companion orders.** Instruction section in dialogue;
   recent-conversation block; standing orders as `bgl_task`. *Gate: telling a
   steward to sell gems produces a task that survives a save and load.*
   *Built (2026-11-19): the recent conversation is the companion's dialogue
   history window (`context.max_events`/`context.max_tokens`, with its
   `bgl.thought` events), not `bgl.recent_conversation_hours`, so it drops out
   after enough activity; orders are `core_bgl_task` rows of kind `order`;
   the dialogue prompt gets a `standing_orders` section. The activity part of
   the instruction section waits for phase 5, when NPCs have activities.*
4. **Safe economy.** Ledger, validator, server-side prices, job production
   table, `bgl.transfer` in the DLL, anomaly guard. Abstract trade and work in
   `observe` mode. *Gate: a scripted LLM that answers absurd prices and counts
   for 100 runs changes no gold beyond the caps.*
   *Server side built (2026-11-19) in simulate mode: `bgl.economy`, `bgl.job`
   (a code catalog, `BglJobs`, gold only), Work and Sell at the market,
   server prices, per-trade and per-day caps, the anomaly guard and
   `core_bgl_ledger`, shown in the journal. Not yet: `bgl.transfer` in the DLL,
   item-producing jobs, BuyItems.*
   *Real deals, buying and selling to named merchants, shop hours and the
   merchant catalog (`bgl.merchant.list`, travel to a merchant) came later;
   see README.md. Still to do: item-producing jobs, haggling or skill-based
   prices.*
5. **Drive mode.** BGL quest slots, StayAtPlace intents with real packages,
   8/8/8 needs, Travel, ReturnHome, FindNPC, ETA and arrival when stuck,
   time-skip reconciliation, release to vanilla, follow-ups. *Gate: a driven
   NPC reaches a city 2 holds away within its ETA, is in bed after an 8-hour
   wait when its activity is Sleep, and companion orders still win.*
   *Phase 5a built (2026-11-20): Travel and Stay. CHIM.esp has 10 Background
   Life slots (CHIM `docs/design/bgl-drive.md`); chim.dll answers
   `bgl.drive`, `bgl.release` and `bgl.drive.list`, and a companion order
   releases the slot first. chim: `BglDrive` (travel to a city, a town or a
   place named in open orders; stay where the NPC is), arrival from positions,
   stuck after twice the walking estimate, release when control or the roster
   changes, and stray slots freed after a load. Not yet then: needs,
   Sleep/Eat/Work packages, FindNPC (needs, Sleep, Eat and FindNPC came later,
   see README.md; work still uses the plain stay package).*
   *ReturnHome and time-skip arrival built (2026-11-21): drives keep where
   they started; `return_home` travels back and releases the slot there; an
   overdue travel away from the player is finished with `bgl.arrive`.*
   *Real travel times built (2026-12-16, slice 1): the game uploads its
   navmesh graph, and travel estimates, "~N h away", the map's route line and
   the courier delay follow the walking route instead of the straight line
   (README.md, "Travel routes on the navmesh"). Not in this slice: spoken
   directions, carriage times, triangle-level road geometry; the engine still
   walks the NPC with its own Travel package.*
6. **Social actions and UI.** SpeakTo between NPCs, SpreadRumors, map page,
   history table, new actions from the list above.
   *SpeakTo built (2026-11-28): conversations while staying with someone near
   (on the roster or not, registered first) and after a deal with a merchant,
   from both profiles. See README.md, "Conversations between NPCs".*
   *Map page built (2026-11-28): the Background Life Map tab with a Refresh
   positions button (`POST /api/v1/bgl/refresh`). See README.md.*
7. **Letters in game.** A special book whose content is pushed from the
   server, with the letter page rendered as a texture.

### Decisions (2026-11-17)

- **NPC-to-NPC `SpeakTo`:** one narrated summary per conversation (one LLM
  call), not real lines. Cheaper and safe for the budget.
- **BGL quest slots:** 10 in `CHIM.esp`; the `drive` roster is capped to the
  slot count.
- **LLM connector:** BGL has its own connector (`bgl.llm_connector_id`); 0
  means BGL is off. No fallback to the dialogue connector.
- **Off-screen arrival:** NPCs travel. Teleport (`bgl.arrive`) only when an NPC
  cannot reach its target.
- **Letters:** their own table, separate from books, and two-way: later the
  player will also write letters to NPCs. How the letter page is drawn in game
  (PHP texture or DLL) is decided in phase 7.

### Notes from testing (2026-11-20)

- **Selling needs travel.** An `observe` NPC sells "at the market here", but
  a steward told to sell gems in Whiterun has to go there first. Travel or
  MoveTo (phase 5, `drive`) should come before trades with a named place or
  merchant: the sale waits until the NPC is at that place. *Done in phase 5a:
  a driven NPC travels first and sells once there, in a later run.*
- **Merchant faction containers.** Belethor and most traders keep what they
  sell in the merchant container of their vendor faction, not in their own
  inventory. The old server had a tool that sent every faction from the game;
  those with a merchant container were stored in the database and used for
  trades. Planned: the DLL sends the factions (with their merchant container,
  buy/sell lists and vendor hours) at load or on request; chim stores them
  (for example `core_merchant_faction`: faction FormID, name, container
  reference, NPCs in it). A trade with a named merchant then checks and moves
  goods and gold against that container, and BuyItems can list what that
  merchant really sells instead of needing a market catalog.

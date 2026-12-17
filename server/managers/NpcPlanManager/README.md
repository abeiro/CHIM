# NPC plans

An NPC plan is an errand the distro assistant writes for one NPC: up to 12 steps the NPC carries out in the
game, one after another, while the player keeps playing. For example: walk to the Bannered Mare, say "Drinks
are on me tonight!", stay an hour, walk to Dragonsreach, hand a guard a note, come back to the player and
follow them.

| File | Does |
|---|---|
| `NpcPlanValidator.php` | Checks the assistant's steps and resolves places; every refusal is a message the assistant reads. |
| `NpcPlanStore.php` | Reads and writes `core_npc_plan`. |
| `NpcPlanRunner.php` | Moves one plan forward from what the game reports. |
| `NpcPlans.php` | Create, report and cancel, for the assistant tools. |
| `../../workers/NpcPlan/NpcPlanWorker.php` | The `npc-plan` worker: one clock reading, then up to 10 plans per run. |
| `client/src/features/schedule/NpcPlanRpc.{h,cpp}` | The game side of `follow_player`, `approach` and `give`. |

## Assistant tools

Available on the web and in game (`AssistantTools`):

- `npc_plan_create {npc, steps[], replace?}`: stores the plan and wakes the worker. Answers the plan id and one
  sentence per step. Refused when no game load is active, the NPC is unknown or ambiguous, is not exactly one
  placed actor, already has an active plan (unless `replace`), or a step is not valid. A player follower is
  refused by the game at the first moving step (`player_teammate`), which ends the plan.
- `npc_plan_status {plan_id | npc}`: the plan's status and each step's state, attempt and reason.
- `npc_plan_cancel {plan_id | npc}`: ends the plan and lets its current game task go (now when the game answers,
  otherwise on the worker's next run).

## Steps

| Type | Fields | Done when |
|---|---|---|
| `travel` | `place` | The game reports the NPC loaded, on the Travel package and at the marker (schedule slot). |
| `stay` | `place`, `minutes` (1-2880) | Travels there first, then a timed Stay at the same marker is reported `stayed` and the clock passed its end. |
| `wait` | `minutes` (1-2880) | The game clock passed the end. The NPC goes about its own day. |
| `say` | `text` (1-300), `mode` `line` or `improvise` | `line`: `plugin.say` was taken and the words had time to be spoken. `improvise`: a short turn (up to 40 words) about the text was spoken. |
| `follow_player` | none | The CHIM Follow order applied (`CompanionOrders::queuePlanFollow`, up to 4096 units from the player) and held for 12 seconds. It is the player's own Follow: it stays after the plan and saves keep it. An order ended within those 12 seconds fails the step with `follow_not_held` (see below). |
| `approach` | `actor_name` (or `player`) | The NPC walked to within 300 units of the actor of that name nearest to it. An actor other than the player more than 1024 units from the NPC is refused (`target_too_far`): put a `travel` step to their place first. |
| `give` | `actor_name`, and `item` + `count` or `note {title, body}` | The NPC walked to within 350 units, then the recipient holds the item or the named note. Same 1024-unit limit as `approach`. |

`approach` and `give` do not replace an order the player (or a reply) gave the NPC: while it holds Wait, Sit,
Sleep, Follow Actor, or Follow when the walk is not to the player, the step is refused or fails with
`player_order_held`, and `on_fail` decides (by default a retry 10 game minutes later, then skip). The player's
Follow carries a walk to the player as it is.

`follow_player` gives the same CHIM Follow the player gives in dialogue, so it ends the same way: combat, a
scene or another quest taking the NPC releases it (`actor_taken_over`; the game log line
`companion_order_taken_over` names which). In an inn an ambient scene can pick up a patron within seconds, so the
step waits 12 seconds with the order held before it reports done; an order ended in that time fails the step
with `follow_not_held` and `on_fail` decides (by default a retry 10 game minutes later). A Follow taken over
after the step is done is not given again.

Places are names from the location catalogue: a game location with a usable marker, or a curated or player
place with its own position. An exact name wins; otherwise the one name that contains the text. Several
matches are refused with their names.

Every step also takes `on_fail` (`skip`, `abort` or `retry`), `retries` (0-3) and, for steps that move,
`timeout_minutes` of game time. Defaults: moving steps retry twice, then skip; `wait` and `say` skip.
Timeouts default to 360 game minutes for `travel` and `stay`, 60 for `approach` and `give`, 30 for
`follow_player`. A retry waits 10 game minutes first, so combat or a busy slot can end. A `player_teammate`
refusal ends the whole plan whatever `on_fail` says.

## How the worker runs a plan

- One clock reading per run (`ScheduleBroker::clock`), then each pending plan, least recently advanced first,
  under the schedule worker's advisory lock (`ScheduleWorker::LOCK_NAMESPACE/LOCK_SCHEDULE`).
- `travel` and `stay` use `schedule.task.apply/status/release` exactly as a destination task does. The token is
  `plan:<plan_id>:<step>:<attempt>` (`:stay` added for a Stay) and is written to the plan's `release` column
  before the call is sent; a step that ends lets it go before the next step starts.
- A daily schedule occurrence holding the NPC gives way: its token is released and the occurrence interrupted.
  The schedule worker starts no new occurrence for an NPC with an active plan, but still settles one already
  running. A pending destination task makes the plan wait.
- A retry starts the step over: a new token, the full marker list, a new improvised turn and new end times.
  A Stay's end is counted from when the Stay is sent, not from arrival.
- A fixed `say` is voiced inside the run, so a slow voice service holds the shared schedule lock meanwhile.
- `follow_player`, `approach` and `give` use `npc_plan.step.apply/status/release` (notify-server allows them
  for the newest game only, and the answer must repeat the load and token).
- An `approach` or `give` walk uses a plan-owned CHIM order package: Follow toward the player, Follow Actor toward
  an actor within 1024 units. The package stands a seated NPC up with its animation and walks it over. On the rig,
  `KeepOffsetFromActor` and `PathToReference` did not move an NPC held by its own package. An actor farther
  away is refused at apply with `target_too_far` (a 2000-3500 unit `PlanApproach` walk never arrived on the rig).
  A walk whose order could not be queued or was not in effect 6 seconds after it was first queued, is walked by
  the `PlanApproach` script after a seated NPC was stood up by a plan-owned Follow order; that helper is asked for
  again only after the previous one returned.
- A plan-owned order is ended by the game itself on arrival, on failure and on `npc_plan.step.release` (done,
  timeout, cancel, retry), whatever the player's distance, also while it is still queued or waiting on its slot.
  Its refusal is not shown to the player, and saves do not keep it, so a load leaves no plan walk behind.
- Limit: `PlanApproach` cannot stop a `PathToReference` it already started (to the marker beside the target, or
  to the target itself, after the offset alone did not move the NPC). Release clears the offset; that path still
  runs until the NPC arrives or the path fails. No proven way to cancel a running `PathToReference` exists in this
  codebase.
- `say` is pushed under the plugin id `chim-npc-plan`; no plugin is installed with that id.
- Nothing is simulated for an NPC the game does not have loaded. A step that cannot finish runs into its timeout.

## Saves and loads

A plan remembers the load session it last ran in and the game time it was made. After another load:

- the held game task is forgotten (the load dropped it);
- a load from before the plan was made marks it `rewound`;
- otherwise the first step finished after the loaded time, and every later step, run again.

`core_npc_plan` rows go with their playthrough (foreign key and `PlaythroughDeleteDAO`).

## Statuses

Plan: `active`, `completed`, `failed`, `cancelled`, `rewound`. Step: `pending`, `active`, `completed`,
`skipped`, `failed`, with the last reason (for example `timeout`, `actor_busy`, `stay_unobserved`,
`target_not_found`, `player_order_held`, `say_not_delivered`).

Server log lines use the channel `NpcPlan` (`npc_plan_created`, `npc_plan_step_started`,
`npc_plan_dispatched`, `npc_plan_step_done`, `npc_plan_step_failed`, `npc_plan_rewound`, `npc_plan_ended`).
The game logs `npc_plan_step_applied`, `npc_plan_walk_ordered`, `npc_plan_walk_order_failed`, `npc_plan_stand_up`,
`npc_plan_stand_order_released`, `npc_plan_walk_issued`, `npc_plan_walk_helper_returned`, `npc_plan_step_handover`, `npc_plan_step_done` and
`npc_plan_step_failed`.

## Not built

- Moving an NPC who follows the player (needs new CHIM.esp order packages).
- A UI page for plans; the assistant tools are the only way in.
- Unique note titles. A plan note shares the letter-note text store, so a title already used by another letter
  rewrites that letter's text. A recipient already holding a note of that title is refused (`note_title_taken`).

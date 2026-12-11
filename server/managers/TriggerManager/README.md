# TriggerManager

Trigger rules let the user make the world react to what the game reports,
without a model deciding whether to react. They also feed the automatic
Director, which turns quiet moments into Director scenes.

The server still never starts speech by itself. A rule only stores a *fire*;
speech fires are spent later by a request the game already makes (a narrator
random or bored line, or a director moment).

## Rules

A rule is stored in `core_trigger_rule` (migration `Version20261208230000`) and
checked by `TriggerRuleDefinition::normalize()`:

| Field | Meaning |
| --- | --- |
| `name`, `enabled` | a label of at most 120 characters; disabled rules never fire |
| `trigger` | `idle` (a quiet moment the game reports) or one recorded event type: `dialogue`, `ambient_dialogue`, `menu_dialogue`, `location`, `npc.action`, `player.action`, `book.read`, `time.skip`, or a plugin event `plugin.<id>.<name>` |
| `conditions` | up to 8 `{path, op, value}` checks on the event payload. `path` is a dotted field such as `action` or `item.name`; `op` is `eq`, `ne`, `contains`, `in` (1 to 20 values), `gt`, `lt` (numbers) or `exists` (no value). Text compares case-insensitively. All must hold |
| `npc_character_id` | when set, the event must involve that NPC (or, for `idle`, the NPC must be nearby); it is also who acts |
| `location_text` | when set, the event's location name must contain it, case-insensitively |
| `hour_from`, `hour_to` | both or neither; a game-hour window that may wrap past midnight |
| `chance` | 1 to 100 percent |
| `cooldown_seconds`, `cooldown_scope` | 0 to 604800 seconds, counted per `rule`, per `npc` or per `location` |
| `priority` | -100 to 100; the higher waiting fire is spent first |
| `action`, `action_text` | what happens, with its text (at most 1,000 characters) |
| `wait_seconds` | 10 to 600: how long a speech fire waits to be spent |

Actions:

- `narrator_line`: the narrator's next random or bored line uses the text as
  its cue (`TriggerNarration`, called from `NarratorCheckpoints`). The
  narrator's own switches, chance and busy checks still decide whether that
  line runs. Not allowed on `idle`, where the narrator's own triggers apply.
- `npc_comment`: the next director moment offers a one-actor scene for the
  rule's NPC (or the closest NPC) with the text as the direction.
- `scene`: the next director moment offers a scene of up to three of the
  nearest NPCs (the rule's NPC first) with the text as the direction.
- `npc_task`: the NPC gets a reminder task at once through `NpcTaskDAO::assign`
  (at most 500 characters). Needs an NPC and an event trigger.

There are at most 200 rules.

## Firing

`TriggerEngine::afterEvent()` runs from `api/v1/context/event.php` after the
receipt is sent, for events of the active playthrough only. It never throws.
`TriggerEngine::forMoment()` runs the `idle` rules for a director moment. For
each enabled rule, in priority order: scope and conditions match, the chance
rolls, and `TriggerDAO::recordFire()` checks the cooldown under an advisory
lock and stores a fire in `core_trigger_fire`. No model is asked.

Fire states: `waiting` (a speech fire not spent yet), `used` (spent by a
narrator line or director moment), `done` (a task that was given) and
`dropped` (refused, expired, or left from an earlier load, with a reason).
Waiting fires of another load session and expired fires are dropped before
any fire is spent.

## Automatic director

`DirectorMoments::decide()` answers `POST /api/v1/dialogue/director-moment`;
the contract, the skip reasons and the budgets are in
[Dialogue API, "Automatic director"](../../api/v1/dialogue/PLAN.md#automatic-director).
In short: everything is off unless Director Mode and `director.auto.enabled`
are on; it stays quiet in combat, during live dialogue, rechat, an open scene
and right after the player spoke; it offers at most
`director.auto.max_per_hour` scenes with `director.auto.min_gap_seconds`
between them. Rule fires go first. Otherwise, within `director.auto.chance`
and `director.auto.max_judgements_per_hour`, the Decisions model picks one pair
of nearby NPCs or none. Moments are stored in `core_director_moment`.

## Editor API

`api/v1/editing/trigger-rules.php`, answered by `api/index.php` before any
plugin hook and before the generic edit route:

| Route | Answer |
| --- | --- |
| `GET /api/v1/edit/trigger-rules` | `{rules, choices, npcs, limits, director}`; each rule carries `last_fired_at` |
| `GET /api/v1/edit/trigger-rules/activity` | `{fires, moments}`, the newest 50 of each |
| `POST /api/v1/edit/trigger-rules` | creates a rule: `201` with the rule, `409` at the rule limit or for an unknown NPC |
| `PATCH /api/v1/edit/trigger-rules/{id}` | replaces the rule with the whole new rule: `200`, `404 unknown_rule`, `409` |
| `DELETE /api/v1/edit/trigger-rules/{id}` | deletes the rule and its fires: `204`, `404 unknown_rule` |

A bad rule is `400` with a message the editor shows. Changes need local access
(`403 forbidden`) and the `X-Chevo-Request: trigger-rules-edit` marker
(`403 invalid_origin`), as on the Factions editor. The UI page is
Configuration → World & Behavior → Triggers (`ui/templates/triggers.twig`).

# NPC actions without PHP

A plugin can give NPCs new actions with only a JSON file and a Papyrus script. The model picks the
action in dialogue, CHIM calls your script, and your script reports what happened. No `entry` class,
`autoload` or PHP is needed.

## The plugin folder

```text
Data/
  Scripts/MyModChim.pex
  CHIM/Plugins/my-mod/
    plugin.json
    assets/actions.json
```

`plugin.json` has no `entry`. It only points `content.actions` at the file:

```json
{
  "id": "my-mod",
  "name": "My Mod",
  "version": "1.0.0",
  "api": "^2.0",
  "content": {"actions": "assets/actions.json"}
}
```

A plugin that also has `hooks`, `actions` (PHP actions) or `workers` still needs `entry` and
`autoload` ([layout.md](layout.md#pluginjson)).

## actions.json

```json
{
  "actions": [
    {
      "id": "heal",
      "label": "Heal",
      "description": "Heal the player with a potion when they are hurt.",
      "script": "MyModChim",
      "params": {"target": ""},
      "confirmation": "ask",
      "rules": {"forbid_state": ["in_combat"]},
      "settings": {
        "amount": {"type": "integer", "default": 50, "min": 1, "max": 500, "label": "Health restored"}
      }
    }
  ]
}
```

At most 64 actions. The model and the game see the wire name `<plugin id with - as _>_<id>`, here
`my_mod_heal`.

| Key | Required | Rule |
| --- | --- | --- |
| `id` | yes | 1 to 41 lowercase letters, digits or `_`, starting with a letter. |
| `description` | yes | What the model is told the action does and when to use it. At most 500 characters. |
| `script` | yes | The Papyrus script whose `OnChimAction` runs the action. |
| `label` | no | Shown in the Actions tab. At most 80 characters. |
| `summary` | no | The one line the model sees in its action list (also shown in the Actions tab), so write what the NPC does and when, such as "Agree to join the player as a follower when they ask". At most 240 characters. The default is taken from `description`. |
| `return_message` | no | Told to the NPC when the action succeeded. Tokens: `{npc}` `{player}` `{target}` `{item}` `{result}`. |
| `category` | no | `movement`, `companion`, `combat`, `trade`, `items`, `social`, `services`, `crime`, `books_music`, `narrator` or `custom` (default). |
| `available_to` | no | `["npc"]`, `["follower"]` or both (default). |
| `params` | no | `{"target": "instruction"}`, `{"item": "instruction"}` or both. An empty instruction uses the standard one. |
| `confirmation` | no | `ask` shows Allow and Cancel in game first; `none` (default) does not. |
| `rules` | no | When the action is offered (below). |
| `enabled` | no | `false` ships the action switched off. Default `true`. |
| `settings` | no | Values the player can change (below). |

Any other key refuses the file. A refused file shows on Server Plugins with every problem listed.

### Rules

Rules only hide an action. All fields are optional:

| Field | Values |
| --- | --- |
| `available_to` | `["npc"]` or `["follower"]` |
| `require_state` / `forbid_state` | Any of `in_combat`, `weapon_drawn`, `sitting`, `sleeping`, `sneaking` (the answering NPC) |
| `require_actor_state` / `forbid_actor_state` | Up to 8 plugin state keys `<plugin id>.<name>` set on the answering NPC with `CHIM_API.SetActorState` |
| `location_type` | `interior` or `exterior` |
| `allow_locations` / `deny_locations` | Part of a location name, any case |
| `hours_from` / `hours_to` | In-game hours 0 to 23, set together. May wrap past midnight. |
| `allow_npcs` / `deny_npcs` | NPC names |
| `allow_factions` / `deny_factions` | NPC knowledge tags |
| `cooldown_seconds` | Real seconds before the same NPC is offered it again |

An unreported NPC state hides a `require_state` action and keeps a `forbid_state` one. Plugin states
work the same way: a key that is not set on the NPC right now hides a `require_actor_state` action and
keeps a `forbid_actor_state` one. Actions are offered on the player's own lines, not on Rechat turns.

### Rules that follow your mod's state

Publish what your mod knows about an NPC with `CHIM_API.SetActorState`, then gate actions on it:

```papyrus
; After your mod recruits npc:
CHIM_API.SetActorState(npc, "my-mod.follower", "Follows the player with My Mod.", 3600)
; After it dismisses npc:
CHIM_API.ClearActorState(npc, "my-mod.follower")
```

```json
{"id": "recruit", "rules": {"forbid_actor_state": ["my-mod.follower"]}}
{"id": "dismiss", "rules": {"require_actor_state": ["my-mod.follower"]}}
```

The text also appears in nearby NPCs' prompts. A state lasts at most 3600 seconds and ends on a game
load, so set it again when it may have expired, for example each time one of your actions runs.

### Settings

Up to 8 per action. Names are 1 to 32 lowercase letters, digits or `_`, starting with a letter.

| Type | Keys |
| --- | --- |
| `integer` | `default`, `min`, `max` (whole numbers, at most 1,000,000 apart) |
| `number` | `default`, `min`, `max` |
| `boolean` | `default` |
| `string` | `default`, optional `min` and `max` length (max 200) |
| `enum` | `default`, `options` (1 to 16 texts) |

Each may have a `label` (60 characters) and a `note` (200 characters). The player sees them on the
action's **Behaviour** tab and can change or reset them.

## Your script

```papyrus
Scriptname MyModChim Hidden

Function OnChimAction(String requestId, String asAction, Actor akActor, ObjectReference akTarget, Float value, String argsJson) Global
    ; argsJson is {"target": "Lydia", "settings": {"amount": 50}}
    ; akTarget is the loaded actor named "Lydia" nearest the player, or None when none is near.
    Actor patient = akTarget as Actor
    If !patient
        patient = CHIM_API.FindNearbyActor("Lydia", 2048.0) ; any other name works the same way
    EndIf
    ; ...do the work...
    CHIM_API.CompleteRequest(requestId, "succeeded", "healed 50 health")
EndFunction
```

- `argsJson` holds the `params` the model filled in and the current `settings`, at most 4 KiB.
- `akTarget` is the loaded actor nearest the player whose name the model gave as `target`, within 4,096
  units, or `None`. The name stays in `argsJson` either way. `CHIM_API.FindNearbyActor(name, radius)`
  finds any other actor by name.
- Answer within 15 seconds with `CHIM_API.CompleteRequest(requestId, status, detail)`: `succeeded`,
  `failed`, `skipped` or `unknown`; `detail` at most 200 bytes.
- When the player cancels the Allow/Cancel question, the script is not called and the NPC is told so.
- The result goes into the NPC's next prompt.

## What the player can change

In the Actions tab the player can edit the text, switch the action on or off, turn Ask on or off,
change its category, cooldown, rules and settings, and reset each to your values. Their edits are kept
when you ship a new version; your new values become the defaults. There is no Delete: the player
disables or uninstalls the plugin instead.

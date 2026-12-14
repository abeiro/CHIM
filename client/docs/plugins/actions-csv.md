# Action CSV files

Add your own NPC actions without writing server PHP. The NPC can choose your action in dialogue. CHIM then calls your Papyrus script, and your script reports the result. The NPC sees that result on its next turn.

There are two ways to ship actions:

- **A loose CSV file:** `Data/CHIM/<source>_actions.csv`. CHIM uploads it each time a save loads. `<source>` is 1 to 24 letters or digits, starting with a letter (case is ignored); a name with any other character is refused.
- **A CHIM 4 plugin:** list the same fields as JSON in `plugin.json` under `content.actions`. See [Plugin data file](#plugin-data-file).

Players can also upload a CSV in **Configuration > Actions > Imported Actions**. That card previews the file first, and has Export and Delete.

## Example

`Data/CHIM/mymod_actions.csv`:

```csv
id,label,summary,description,return_message,category,available_to,script,params,confirmation,rules,enabled,import_version
heal,Heal wounds,Heal someone with a potion.,"Heal the player or a companion with a healing potion from your pack. Use it when someone is hurt and asks for help.","You healed {target}: {result}.",services,npc|follower,MyModChim,target=Who to heal; the player or a companion's name,ask,"{""forbid_state"":[""in_combat""]}",true,1
```

In this example:

- The action's wire name is `mymod_heal`.
- The NPC is asked to name a target.
- The game asks the player **Allow** or **Cancel** before the action runs.
- The action is hidden while the NPC is fighting.

## Columns

The header row is required. Column order and letter case do not matter. An unknown column refuses the whole file, so a typo is caught.

| Column | Required | Meaning |
| --- | --- | --- |
| `id` | yes | Your action key: lowercase letters, digits and `_`, at most 41 characters. The wire name is `<source>_<id>`, for example `mymod_heal`. It must not clash with a built-in action, a plugin action or another source's action. |
| `description` | yes | What the model reads about the action, 1 to 500 characters. Say when to use it. |
| `script` | yes | The Papyrus script with your global `OnChimAction` function. |
| `label` | no | Display name in the Actions tab, at most 80 characters. The default is made from the id. |
| `summary` | no | One line, at most 240 characters. It is used when the model first picks an action. The default is the first sentence of the description. |
| `return_message` | no | What the NPC is told after the action succeeds, at most 240 characters. Tokens: `{npc}` `{player}` `{target}` `{item}` `{amount}` `{result}`. `{result}` is your script's result text. Leave it empty for the standard wording ("Heal wounds: happened - …"). |
| `category` | no | One of `movement`, `companion`, `combat`, `trade`, `items`, `social`, `services`, `crime`, `books_music`, `narrator` or `custom` (the default). |
| `available_to` | no | `npc`, `follower` or `npc\|follower` (the default). |
| `params` | no | The arguments the model fills in: `target`, `item` or `target\|item`. Add `=instruction` to tell the model what to write. The default is "named exactly as in the conversation". |
| `confirmation` | no | `none` (the default) or `ask`. With `ask`, the player sees Allow and Cancel first. |
| `rules` | no | A JSON object of offer rules. See [Rules](#rules). |
| `enabled` | no | `true` (the default) or `false`. |
| `import_version` | no | A whole number. The default is 0. See [Updating your file](#updating-your-file). |

The file limits are 256 KiB and 64 actions. The file must be UTF-8. If any row has a problem, nothing in the file is imported, and the problem is listed with its line number. The game log and the Actions tab preview both show these problems.

## Rules

Rules only hide an action. They never offer one the game did not allow on that line. All fields are optional:

| Field | Values |
| --- | --- |
| `available_to` | `["npc"]` or `["follower"]` |
| `require_state` / `forbid_state` | Any of `in_combat`, `weapon_drawn`, `sitting`, `sleeping`, `sneaking`. These describe the NPC that answers. |
| `location_type` | `interior` or `exterior` |
| `allow_locations` / `deny_locations` | Place names. Part of the location name is enough, and case does not matter. |
| `hours_from` / `hours_to` | In-game hours from 0 to 23, set together. The window may wrap past midnight, for example 20 to 5. |
| `allow_npcs` / `deny_npcs` | NPC names |
| `allow_factions` / `deny_factions` | NPC knowledge tags |
| `cooldown_seconds` | Real seconds before the same NPC is offered the action again after it last ran |

Sometimes the game did not report an NPC's state. Then a `require_state` rule hides the action, and a `forbid_state` rule keeps it. Your actions are offered on the player's own lines, not on Rechat turns between NPCs. Players can change every rule in the Actions tab. Until they save rules of their own, your rules and your `available_to` column apply. Saving no rules at all goes back to yours.

## Your script

Write a global function with this signature, as for plugin actions ([game API](game-api.md#actions-run-in-game)):

```papyrus
Scriptname MyModChim Hidden

Function OnChimAction(String requestId, String actionName, Actor npc, ObjectReference target, Float value, String argsJson) Global
    ; argsJson is {"target": "Lydia"} with the arguments the model filled in.
    ; target is always None: names travel in argsJson.
    ; ...do the work...
    CHIM_API.CompleteRequest(requestId, "succeeded", "healed 50 health")
EndFunction
```

- Answer within 15 seconds with `CHIM_API.CompleteRequest(requestId, status, detail)`. The status is `succeeded`, `failed`, `skipped` or `unknown`. The detail is at most 200 bytes.
- No answer counts as expired.
- If the player cancels the Allow/Cancel question, your script is not called. The NPC is told the player cancelled it.
- The result goes into the NPC's next prompt: your `return_message` when the action succeeded, or the standard wording otherwise.

## Updating your file

CHIM reads your file each time a save loads. Changes apply like this:

- **New `id`:** the action is added.
- **Same `id`:** the action is replaced only when your `import_version` is higher than the stored one. Raise `import_version` when you change an action.
- **`id` you removed from the file:** the action is deleted, along with the player's edits to it.

The player's edits (text, switch, confirmation, category, rules, cooldown) are stored separately from your file, so a re-import keeps them. Players can reset an edit, or delete an action or a whole source, in the Actions tab.

## Plugin data file

A CHIM 4 plugin can ship the same actions with no PHP code. Point `content.actions` at a JSON file under `assets/`:

```json
{ "content": { "actions": "assets/actions.json" } }
```

```json
{ "actions": [
  { "id": "heal", "description": "Heal the player with a potion.", "script": "MyModChim", "params": "target", "confirmation": "ask", "rules": { "forbid_state": ["in_combat"] }, "import_version": 1 }
] }
```

Each object uses the CSV column names as keys. The wire name is `<plugin id with - as _>_<id>`. The actions are offered only while the plugin is enabled, and they follow the plugin's version: no Delete is offered for them.

# language

An NPC script is a list of nodes the game runs while the player plays. Send it as `program` to `npc_script_run`.
Every node is an object with a `type`. Nodes run in order; blocks hold lists of nodes.

## Values

Wherever a value goes (arguments, `self`, `set`, conditions):

- a number, text, `true` or `false`, or a list of values;
- `{"actor": "Ysolda"}`: an NPC CHIM knows, by name (one placed NPC); `{"actor": "player"}` is the player;
- `{"ref": "player"}`: the player;
- `{"form": "Skyrim.esm:0x0001A66E"}`: any form by plugin and form id (look ids up with `sql_read`: `core_npc_actor`
  has `plugin, refid, base_plugin, base_formid` of known NPCs, `core_item_description` has `plugin, baseid, name`);
  `{"form": "0xFF000ABC"}` for a reference made in game;
- `{"var": "guard"}`: the current value of a variable (none before it is set);
- `{"none": true}` or `null`: Papyrus None.

A Papyrus call that returns a form gives `{"plugin", "id", "name"}`; keep it in a variable with `into` and pass
`{"var": ...}` later.

## Leaves

- `papyrus {script, function, self?, args?, into?, timeout_s?}`: calls any Papyrus function. Leave `self` out for a
  global function (`Debug`, `Game`, `Utility`); give the form for a method (`Actor`, `ObjectReference`, a quest's own
  script). `args` lists every parameter in order, defaults included: Papyrus does not fill them in.
  `into` stores the return value. `timeout_s` (default 30, up to 600) is for latent calls such as `PathToReference`.
  A wrong name, count or type is refused with the function's signature; use `papyrus_describe` to look one up.
- `console {command, self?}`: one console line, as typed with `self` selected (`placeatme` only without `self`).
- `set {var, value}` or `set {var, add}`: stores a value, or adds a number.
- `log {text}`: a line in the script's status log.
- `wait {seconds}` (1-3600, real time) or `wait {minutes}` (game minutes).
- NPC plan steps, each with `actor` (the NPC who does it): `travel {actor, place}`, `stay {actor, place, minutes}`,
  `say {actor, text, mode}` (mode `line` or `improvise`), `approach {actor, target}` (an actor near the NPC, or
  "player"), `give {actor, target, item, count}` or `give {actor, target, note {title, body}}`, `follow_player {actor}`.
  They take `on_fail` (`skip`, `abort` or `retry`), `retries` and `timeout_minutes` as in `npc_plan_create`.
  `approach` and `follow_player` also take `{"actor": {"var": "guard"}}` for an NPC the script placed. Give it a few
  seconds (`wait {seconds: 5}`) first, so CHIM has picked it up. For a named NPC, use its name, so the script
  claims it and its daily schedule waits.

## Blocks

- `if {cond, then, else?}`.
- `repeat {times, body}` (1-100 rounds) or `repeat {until, body}`: `until` is checked before every round (at most 500).
- `wait_until {cond, timeout_s, poll_ms?}`: waits until `cond` holds. The game checks it every `poll_ms` (250 or more,
  default 500), so a short moment is not missed. A timeout goes on to the next node; give `on_fail: "abort"` to end the
  script instead.
- `parallel {branches, join?}`: 2-6 lists of nodes run at once. `join` `all` (default) waits for every branch, `any`
  for the first and stops the others. Variables are shared; the last write wins.

## Conditions

`{"left": A, "op": "<", "right": B}` with `op` one of `== != < <= > >=`, or `{"left": A}` alone (true when A is true,
non-zero, non-empty or a form). Join with `{"all": [...]}`, `{"any": [...]}`, `{"not": {...}}`, up to 3 deep. An
operand is a value or `{"call": {script, function, self?, args?}}` (at most 8 calls per condition). Text compares
ignoring case; forms compare by plugin and id.

## Failures

Every node takes `on_fail`: `abort` (default; the script ends failed and names the node, as in
`program[2].then[0]: bad_args: ...`) or `skip` (go on). `npc_script_status` shows each thread, where it is, what it
waits on, the variables and the log.

## Limits

200 nodes, blocks 6 deep, 6 parallel branches, 64 instructions per worker run, 5000 instructions in all, 8 Papyrus
calls running at once, 20 placed references, 2 hours, 5 running scripts. Not allowed: `Delete`, `Disable`,
`DisableNoWait`, `SetRace` or `Kill` on the player; `Debug.QuitGame`, `Game.QuitToMainMenu`; console `qqq`,
`quitgame`, `save`, `load`, and `disable` or `markfordelete` on the player. Everything else is allowed, quest stages
and deletes included.

## When it ends

Player controls the script took (`Game.DisablePlayerControls`, `Game.SetPlayerAIDriven`) are given back. With
`cleanup: true`, references it placed with `PlaceAtMe` or `PlaceActorAtMe` are disabled and deleted. NPCs named in
the script (and in `actors`) skip their daily schedule while it runs.

After the player loads a save, the script goes back to its last top-level node at or before the loaded time, with
the variables it had then. A placed reference the game no longer has is stale: a node that uses it fails with
`stale_ref`. A load from before the script started ends it (`rewound`).

# papyrus

Common Papyrus functions. `papyrus_describe` gives the live signature of any function, mods' scripts included.
Methods take `self`; global functions do not. Every argument is required.

- `Debug.Notification(String asNotificationText)` global: a corner message.
- `Debug.MessageBox(String asMessageBoxText)` global.
- `Debug.SendAnimationEvent(ObjectReference arRef, String asEventName)` global: plays an animation event on an actor.
- `Game.GetPlayer()` global, returns Actor.
- `Game.GetFormFromFile(Int aiFormID, String asFilename)` global, returns Form.
- `Utility.Wait(Float afSeconds)` global (latent).
- `Utility.RandomInt(Int aiMin, Int aiMax)` global, returns Int; `Utility.RandomFloat(Float afMin, Float afMax)`.
- `Utility.GetCurrentGameTime()` global, returns Float (days passed).
- `GlobalVariable.GetValue()` on a global; the hour of the day is `GameHour`, `{"form": "Skyrim.esm:0x00000038"}`.
- `ObjectReference.PlaceAtMe(Form akFormToPlace, Int aiCount, Bool abForcePersist, Bool abInitiallyDisabled)` returns
  ObjectReference.
- `ObjectReference.PlaceActorAtMe(ActorBase akActorToPlace, Int aiLevelMod, EncounterZone akZone)` returns Actor
  (`aiLevelMod` 0-4, 4 is boss; `akZone` None). Place NPCs from a fixed actor base of a plugin (`core_npc_actor`
  `base_plugin, base_formid`). A leveled base, or a base the console made (an `FF...` id from `help`), gives an NPC
  the game removes again after about 25 seconds.
- `ObjectReference.MoveTo(ObjectReference akTarget, Float afXOffset, Float afYOffset, Float afZOffset, Bool abMatchRotation)`.
- `ObjectReference.GetDistance(ObjectReference akOther)` returns Float (game units; 70 is about a metre).
- `ObjectReference.Enable(Bool abFadeIn)`, `ObjectReference.Disable(Bool abFadeOut)`, `ObjectReference.Delete()`.
- `ObjectReference.AddItem(Form akItemToAdd, Int aiCount, Bool abSilent)`.
- `ObjectReference.RemoveItem(Form akItemToRemove, Int aiCount, Bool abSilent, ObjectReference akOtherContainer)`.
- `ObjectReference.GetItemCount(Form akItem)` returns Int.
- `Actor.StartCombat(Actor akTarget)`, `Actor.StopCombat()`, `Actor.IsInCombat()` returns Bool.
- `Actor.GetActorValuePercentage(String asValueName)` returns Float 0-1 (`"Health"`, `"Magicka"`, `"Stamina"`).
- `Actor.GetActorValue(String asValueName)`, `Actor.DamageActorValue(String asValueName, Float afDamage)`,
  `Actor.RestoreActorValue(String asValueName, Float afAmount)`.
- `Actor.IsBleedingOut()`, `Actor.IsDead()` return Bool.
- `Actor.Resurrect()`.
- `Actor.PlayIdle(Idle akIdle)` returns Bool.
- `Actor.EvaluatePackage()`.
- `Actor.PathToReference(ObjectReference aTarget, Float afWalkRunPercent)` returns Bool (latent: give `timeout_s`).
- `Actor.SetRelationshipRank(Actor akOther, Int aiRank)`.
- `Actor.EquipItem(Form akItem, Bool abPreventRemoval, Bool abSilent)`.
- `Actor.SetAlert(Bool abAlerted)`, `Actor.SetDontMove(Bool abDontMove)`, `Actor.SetRestrained(Bool abRestrained)`.

Two NPCs of the same faction may refuse to fight. `StartCombat` both ways is usually enough; `SetRelationshipRank`
to -4 makes them real enemies who fight to the death (seen in game), so only use it for a real fight. For a brawl,
make both fighters essential first (`ActorBase.SetEssential`) and set it back afterwards, and check `IsBleedingOut`
or `IsDead`. Skyrim restores health when combat ends, so read health before `StopCombat`. Guards may join a brawl.

# examples

A brawl that nobody dies in, stopped when one fighter is nearly beaten, and won by whoever has more health left:

```json
[
  {"type": "papyrus", "script": "Actor", "function": "GetActorBase", "self": {"actor": "Sinmir"}, "into": "sinmir_base"},
  {"type": "papyrus", "script": "Actor", "function": "GetActorBase", "self": {"actor": "Hulda"}, "into": "hulda_base"},
  {"type": "papyrus", "script": "ActorBase", "function": "SetEssential", "self": {"var": "sinmir_base"}, "args": [true]},
  {"type": "papyrus", "script": "ActorBase", "function": "SetEssential", "self": {"var": "hulda_base"}, "args": [true]},
  {"type": "parallel", "branches": [
    [{"type": "approach", "actor": "Sinmir", "target": "Hulda"}],
    [{"type": "approach", "actor": "Hulda", "target": "Sinmir"}]]},
  {"type": "papyrus", "script": "Actor", "function": "StartCombat", "self": {"actor": "Sinmir"}, "args": [{"actor": "Hulda"}]},
  {"type": "papyrus", "script": "Actor", "function": "StartCombat", "self": {"actor": "Hulda"}, "args": [{"actor": "Sinmir"}]},
  {"type": "wait_until", "timeout_s": 120, "cond": {"any": [
    {"left": {"call": {"script": "Actor", "function": "GetActorValuePercentage", "self": {"actor": "Sinmir"}, "args": ["Health"]}}, "op": "<", "right": 0.3},
    {"left": {"call": {"script": "Actor", "function": "GetActorValuePercentage", "self": {"actor": "Hulda"}, "args": ["Health"]}}, "op": "<", "right": 0.3},
    {"left": {"call": {"script": "Actor", "function": "IsBleedingOut", "self": {"actor": "Sinmir"}}}},
    {"left": {"call": {"script": "Actor", "function": "IsBleedingOut", "self": {"actor": "Hulda"}}}}]}},
  {"type": "papyrus", "script": "Actor", "function": "GetActorValuePercentage", "self": {"actor": "Sinmir"}, "args": ["Health"], "into": "sinmir_hp"},
  {"type": "papyrus", "script": "Actor", "function": "GetActorValuePercentage", "self": {"actor": "Hulda"}, "args": ["Health"], "into": "hulda_hp"},
  {"type": "papyrus", "script": "Actor", "function": "StopCombat", "self": {"actor": "Sinmir"}},
  {"type": "papyrus", "script": "Actor", "function": "StopCombat", "self": {"actor": "Hulda"}},
  {"type": "papyrus", "script": "ActorBase", "function": "SetEssential", "self": {"var": "sinmir_base"}, "args": [false]},
  {"type": "papyrus", "script": "ActorBase", "function": "SetEssential", "self": {"var": "hulda_base"}, "args": [false]},
  {"type": "if", "cond": {"left": {"var": "hulda_hp"}, "op": ">", "right": {"var": "sinmir_hp"}},
   "then": [{"type": "say", "actor": "Hulda", "text": "Enough! Drinks are on the loser."}],
   "else": [{"type": "say", "actor": "Sinmir", "text": "Ha! Pour me another, Hulda."}]}
]
```

A summoned NPC that walks to the player, speaks and vanishes (run with `cleanup: true`):

```json
[
  {"type": "papyrus", "script": "ObjectReference", "function": "PlaceActorAtMe", "self": {"ref": "player"},
   "args": [{"form": "Skyrim.esm:0x000XXXXX"}, 1, null], "into": "guard"},
  {"type": "wait", "seconds": 5},
  {"type": "approach", "actor": {"var": "guard"}, "target": "player"},
  {"type": "papyrus", "script": "Debug", "function": "Notification", "args": ["The guard salutes you."]},
  {"type": "wait", "seconds": 60},
  {"type": "papyrus", "script": "ObjectReference", "function": "Disable", "self": {"var": "guard"}, "args": [true]},
  {"type": "papyrus", "script": "ObjectReference", "function": "Delete", "self": {"var": "guard"}}
]
```

Dance until the player walks up:

```json
[
  {"type": "repeat", "until": {"left": {"call": {"script": "ObjectReference", "function": "GetDistance", "self": {"actor": "Ysolda"}, "args": [{"ref": "player"}]}}, "op": "<", "right": 200},
   "body": [
    {"type": "papyrus", "script": "Debug", "function": "SendAnimationEvent", "args": [{"actor": "Ysolda"}, "IdleCiceroDance1"]},
    {"type": "wait", "seconds": 5}]},
  {"type": "papyrus", "script": "Debug", "function": "SendAnimationEvent", "args": [{"actor": "Ysolda"}, "IdleForceDefaultState"]}
]
```

By the hour of the day:

```json
[
  {"type": "if", "cond": {"left": {"call": {"script": "GlobalVariable", "function": "GetValue", "self": {"form": "Skyrim.esm:0x00000038"}}}, "op": ">=", "right": 20},
   "then": [{"type": "travel", "actor": "Carlotta Valentia", "place": "The Bannered Mare"}],
   "else": [{"type": "travel", "actor": "Carlotta Valentia", "place": "Whiterun Marketplace"}]}
]
```

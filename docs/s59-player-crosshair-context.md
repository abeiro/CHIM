# C1 player crosshair context — S59

`DialogueSnapshot::crosshairTarget` is an optional value containing `rid`, optional
`name`, and `formType`. RequestHandler serializes it as top-level snapshot
`crosshair_target: null | {rid,name,form_type}`. It never replaces listener `target`
or rewrites literal player speech.

GameDialogueSource reads the existing CrosshairPickData result on the game thread
after the existing game/context/turn/chat-ownership fences. The local smart pointer
does not leave that task. Only copied plain values reach workers. Missing pick,
self, zero reference, disabled/deleted/unloaded target, different player cell or
unsupported base type returns null. Names are read at most 1024 bytes, sanitized
and cut at a UTF-8 boundary to 256 bytes; empty names become null. No new raycast,
scan, JEV, inventory access, network exchange or model call.

The allowlist uses actor plus base-object types door, container, weapon, activator,
talking_activator, armor, book, ingredient, light, misc, flora, furniture, ammo,
key, alchemy_item, soul_gem, static, movable_static and tree. These labels describe
an observation only. FF runtime IDs do not establish persistent identity. Neither
the listener selection nor existing approval/action binding paths use this field.
Later actions independently re-resolve exact runtime references.

## Paired server requirement

The new server validates exact keys, a nonzero uppercase eight-hex runtime ID,
null/bounded name and allowed type. It stores the field inside existing snapshot
JSON and labels nonnull facts as the PLAYER's untrusted observation. It does not
attribute that observation to an NPC, create a character, activate an object or
grant inventory/action authority. Names stay JSON data, not instructions.

Old clients may omit the field. The new server preserves their canonical snapshot
and prompt. New clients send explicit null when unavailable; an old exact-key
server rejects even null with `400 invalid_snapshot`. No silent fallback or field
stripping is implemented. Matching client/server files are required; no schema or
version bump is added. Existing S57 schema29 installation gates still apply.

## Validation

- x64 Release DLL/probe compiled against the pinned CommonLib; diagnostics Off.
- 13 synthetic capture cases through the actual compiled RequestHandler and real
  HTTP/PHP gateway: 80/80. Svenja stays listener while Ari is observed; null,
  unnamed, same-name/different-reference, dynamic reference, door/container/weapon,
  instruction-like names, load/reconnect and stale notifications are exercised.
- Persisted compiled captures through real server context/prompt: 84/84, including
  no added character/activation/action binding, player-only attribution, unchanged
  user speech and old-server validator refusal.
- Server malformed/fence/duplicate/conflict/context checks: 71/71. Omitted legacy
  and browser prompts remain byte-identical; growth comparison: 3/3.

All game capture inputs are synthetic. Compilation does not validate Skyrim
crosshair timing, cached-pick behavior, disappearing references or actual engine
types/names. Native render/input, model response and heard audio remain untested.
No installed deployment, package, laptop action or provider call. The pre-C1 S57
DLL and S58 Data assets stay unchanged at their original paths; S52/S54 remain
frozen. See the paired ChimServer document for bounds and authority details.

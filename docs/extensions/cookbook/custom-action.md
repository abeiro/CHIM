# 2. A custom AI action with a Papyrus callback

Goal: an NPC may decide to give the player a torch. The game does the giving.

| Part | Status |
|---|---|
| `VersionedActionProvider`, `provides.actions` | built (API 1.2) |
| Manifest `actions` with `game.script`, `cooldown_seconds`, `available_to` | built (API 1.6, step 3) |
| `OnChimAction`, `CompleteRequest`, `extension.action.completed`, `followUp()` | built (API 1.6, step 3) |
| `cooldown_scope`, later results with `firstResult` | built (API 1.8.0) |

## Manifest

```json
{
  "id": "torch-bearer",
  "name": "Torch Bearer",
  "version": "1.0.0",
  "api": "^1.6",
  "entry": "TorchBearer\\TorchBearerExtension",
  "autoload": {"psr-4": {"TorchBearer\\": "src/"}},
  "hooks": ["dialogue.context.sections", "extension.action.completed"],
  "provides": {"actions": ["GiveTorch"]},
  "actions": {
    "GiveTorch": {
      "cooldown_seconds": 300,
      "available_to": ["follower"],
      "game": {"script": "TorchBearerChim"}
    }
  }
}
```

Since API 1.6 actions no longer need `dialogue.reply.parsed`, so this extension keeps line
streaming ([server-api.md](../server-api.md#streaming-warning)).

## PHP

```php
final class GiveTorch implements VersionedActionProvider
{
    public function name(): string { return 'GiveTorch'; }

    public function declaration(): ActionContract { return ActionContract::server('GiveTorch'); }

    public function description(ContextSectionsPayload $context): ?string
    {
        return 'Hand the player a torch when it is dark or they ask for light.';
    }

    public function execute(ActionCall $call): ActionOutcome
    {
        return ActionOutcome::accepted(null, ['count' => 1]);
    }

    public function chosen(DialogueReplyPayload $reply): DialogueReplyPayload { return $reply; }
}

// In register():
$registrar->action(new GiveTorch());
$registrar->filter('extension.action.completed', static function (ActionCompletedPayload $done): ActionCompletedPayload {
    return $done->status === 'succeeded'
        ? $done->followUp('Tell the player to keep the torch away from your hair.')
        : $done;
});
```

## Papyrus

```papyrus
Scriptname TorchBearerChim Hidden

Function OnChimAction(String requestId, String asAction, Actor akActor, ObjectReference akTarget, Float value, String argsJson) Global
    Light torch = Game.GetFormFromFile(0x0001D4EC, "Skyrim.esm") as Light
    If asAction != "GiveTorch" || !torch
        CHIM_API.CompleteRequest(requestId, "skipped", "")
        Return
    EndIf
    Game.GetPlayer().AddItem(torch, 1)
    CHIM_API.CompleteRequest(requestId, "succeeded", "gave 1 torch")
EndFunction
```

## Flow

1. Core offers `GiveTorch` only to followers, and not again for 300 seconds after one used it.
2. The NPC picks it. chevo runs `execute()`.
3. `chim.dll` calls `TorchBearerChim.OnChimAction` with `argsJson` = `{"count":1}`.
4. The script answers `CompleteRequest`. Without an answer in 15 seconds the result is `expired`.
5. chevo fires `extension.action.completed`. `followUp()` makes the NPC say one more line.

Add `"confirmation": "prisma_action"` to ask the player first.

## Variations (API 1.8.0)

- **One torch for the whole party.** Add `"cooldown_scope": "all"` (and raise `api` to `^1.8`). The
  300 seconds then count across every NPC, not per NPC.
- **Hide it in some turns.** Return null from `description()` to hide this action. To hide a core
  action too, return `$payload->withoutActions(['give_item_to'])` from a
  `dialogue.context.sections` filter.
- **Results in stages.** A later `POST extensions/action-result` with the same `request_id` (within
  600 seconds) runs `extension.action.completed` again with `firstResult` false. Check it before
  calling `followUp()`, so the NPC speaks once.

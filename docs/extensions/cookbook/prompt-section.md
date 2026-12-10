# 1. Prompt section from game state

Goal: a survival mod tells NPCs how hungry the player is.

| Part | Status |
|---|---|
| `sendContextEvent` from Papyrus, `event_types` | built |
| `game.event.recorded`, `store()`, `dialogue.context.sections` | built |
| The section on every AI turn, `turnKind` | planned (step 2) |
| `SetActorState` as a lighter alternative | planned (step 3) |

## Manifest

```json
{
  "id": "hunger-notes",
  "name": "Hunger Notes",
  "version": "1.0.0",
  "api": "^1.4",
  "entry": "HungerNotes\\HungerNotesExtension",
  "autoload": {"psr-4": {"HungerNotes\\": "src/"}},
  "hooks": ["game.event.recorded", "dialogue.context.sections"],
  "provides": {"context_sections": ["player_hunger"], "context_event_types": ["hunger_changed"]},
  "settings": {"include_hunger_changed": {"type": "boolean", "default": true, "label": "NPCs notice hunger"}},
  "event_types": {
    "hunger_changed": {
      "description": "The player's hunger level changed.",
      "fields": {"level": {"type": "enum", "options": ["fed", "peckish", "hungry", "starving"]}},
      "roles": ["player"],
      "visible_to_npcs": false
    }
  }
}
```

`visible_to_npcs: false` keeps the raw event out of NPC histories; the section below says it better.

## Papyrus

```papyrus
Function ReportHunger(String level)
    Actor[] actors = new Actor[1]
    actors[0] = Game.GetPlayer()
    String[] roles = new String[1]
    roles[0] = "player"
    CHIM_Functions.sendContextEvent("ext.hunger-notes.hunger_changed", actors, roles, "{\"text\":\"The player is " + level + ".\",\"level\":\"" + level + "\"}")
EndFunction
```

## PHP

```php
public function register(ExtensionRegistrar $registrar): void
{
    $context = $registrar->context();

    // Keep the newest level per playthrough.
    $registrar->on('game.event.recorded', static function (GameEventRecordedEvent $event) use ($context): void {
        if ($event->eventType === 'ext.hunger-notes.hunger_changed') {
            $context->store()->set('level:' . $event->playthroughId, (string) ($event->payload['level'] ?? 'fed'));
        }
    });

    // Show it to every NPC who speaks.
    $registrar->filter('dialogue.context.sections', static function (ContextSectionsPayload $sections) use ($context): ContextSectionsPayload {
        $level = $context->store()->get('level:' . $sections->playthroughId, 'fed');
        if ($level === 'fed') {
            return $sections;
        }

        return $sections->withExtensionSection('player_hunger', ["The player looks {$level}."], 'nearby_actors');
    });
}
```

## Notes

- `game.event.recorded` is deferred, so the section updates a moment after the event.
- `store()` does not follow saves. Use `saveStore()` (step 2) if a loaded save must bring back the
  old level.
- Until step 2 the section shows only on player turns. From step 2 it shows on every AI turn; check
  `$sections->turnKind()` to leave it out of, for example, `narrator` turns.
- For per-NPC facts that change fast, `CHIM_API.SetActorState(npc, "hunger-notes.level", "starving", 600)`
  (step 3) needs no PHP at all.

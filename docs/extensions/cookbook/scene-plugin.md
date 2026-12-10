# 4. A scene plugin

Goal: an animation framework integration, in the style of an OStim add-on. While a scene runs,
the actors are busy, CHIM does not drive or interrupt them, other NPCs stay quiet, and the scene
gets its own lines. Afterwards one partner says something about it.

| Part | Status |
|---|---|
| `event_types`, `sendContextEvent`, `requestExtensionComment` | built |
| Busy mouth (local only) | built |
| `CHIM_SpeechStarted` / `CHIM_SpeechStopped` | built |
| `ReleaseActor`, `BeginOverride`, busy mouth told to the server | built (API 1.6, step 3) |
| `dialogue.unprompted.decide` with `claim()` and `skip()` | built (API 1.6, step 3) |
| `game()->startTurn()` | built (API 1.6, step 3) |
| `requires.plugins` | built (step 1) |

## Manifest (parts)

```json
"requires": {"plugins": ["OStim.esp"]},
"hooks": ["game.event.recorded", "dialogue.unprompted.decide", "dialogue.extension_comment"],
"provides": {"context_event_types": ["scene_started", "scene_ended"]},
"settings": {
  "include_scene_started": {"type": "boolean", "default": true},
  "include_scene_ended": {"type": "boolean", "default": true}
},
"event_types": {
  "scene_started": {"description": "A scene started.", "fields": {"scene": {"type": "string"}}, "roles": ["partner"]},
  "scene_ended": {"description": "A scene ended.", "fields": {"scene": {"type": "string"}}, "roles": ["partner"]}
}
```

## Papyrus: start and end

```papyrus
Function OnSceneStart(Actor[] partners, String sceneName, String sceneId)
    Int i = 0
    While i < partners.Length
        CHIM_API.ReleaseActor(partners[i], sceneId)                       ; CHIM stops moving them
        CHIM_API.BeginOverride(partners[i], "busy", "true", sceneId)      ; no AI lines, server told
        CHIM_API.BeginOverride(partners[i], "listen_distance", "256", sceneId)
        i += 1
    EndWhile
    CHIM_API.SendContextEvent("ext.my-scenes.scene_started", partners, PartnerRoles(partners.Length), "{\"text\":\"A private scene started.\",\"scene\":\"" + sceneName + "\"}")
EndFunction

Function OnSceneEnd(Actor[] partners, String sceneName, String sceneId)
    CHIM_API.EndOverride(sceneId)
    CHIM_API.ResumeActor(sceneId)
    CHIM_API.SendContextEvent("ext.my-scenes.scene_ended", partners, PartnerRoles(partners.Length), "{\"text\":\"The scene ended.\",\"scene\":\"" + sceneName + "\"}")
    CHIM_API.RequestComment(partners[0], "ext.my-scenes.scene_ended", "{\"scene\":\"" + sceneName + "\"}")
EndFunction
```

Overrides and releases end on a game load or cell change too, so a scene that crashes never leaves
CHIM's settings changed. Use `CHIM_SpeechStarted` and `CHIM_SpeechStopped` if an animation must
wait for a line to finish.

## PHP: keep the scene quiet and speak for it

```php
// The server keeps the active scene in the save-aware store, so a reload clears it.
$registrar->on('game.event.recorded', static function (GameEventRecordedEvent $event) use ($context): void {
    if ($event->eventType === 'ext.my-scenes.scene_started') {
        $context->saveStore()->set('scene', ['name' => $event->payload['scene'], 'partners' => array_values(array_filter(array_column($event->charactersPresent, 'character_id')))]);
    } elseif ($event->eventType === 'ext.my-scenes.scene_ended') {
        $context->saveStore()->delete('scene');
    }
});

// While a scene runs: no narration, no idle lines from bystanders; partners speak with our prompt.
$registrar->filter('dialogue.unprompted.decide', static function (UnpromptedDecisionPayload $decision) use ($context): UnpromptedDecisionPayload {
    $scene = $context->saveStore()->get('scene');
    if ($scene === null) {
        return $decision;
    }
    if (in_array($decision->kind, ['narration', 'director', 'bgl', 'greeting'], true)) {
        return $decision->skip('scene in progress');
    }
    if ($decision->kind === 'idle' && $scene['partners'] !== []) {
        return $decision->claim($scene['partners'][0], 'Murmur one short line to your partner about the moment.', 15);
    }

    return $decision;
});

// The comment after the scene.
$registrar->filter('dialogue.extension_comment', static function (ExtensionCommentPayload $comment): ExtensionCommentPayload {
    return $comment->name() === 'scene_ended'
        ? $comment->withPrompt('Say one warm line about what just happened.', 'A private scene just ended.', 20)
        : $comment;
});
```

Each `charactersPresent` entry holds `character_id` (or `player`), `role` and `rid`. The player has
no `character_id`, so the filter above drops it.

## Narration over the whole scene

A worker or a route can give the scene a narrator line at any time:

```php
$context->game()->startTurn(GameService::NARRATOR, 'Describe the room settling into quiet, in one sentence.');
```

`startTurn` waits for the current line, runs every dialogue hook with `turnKind` = `extension_turn`
and stores the line like any reply.

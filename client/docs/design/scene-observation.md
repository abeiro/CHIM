# Scene observation

Every request that asks an NPC to speak says what is going on right now, read
once on the game thread when the request is built. Nothing is polled or kept,
so a reading is never older than its request.

`SceneObservation` is the one builder. It writes only while the server's health
answer has `capabilities.scene_observation: true`.

| Request | What is added |
|---|---|
| Typed or spoken line, action result, Soulgaze, book summary, continue | `scene_observation`: the listener's state, the player's look. The line already carries location, actors, condition and inventory. |
| Rechat follow-up | `scene_observation`: location, actors, player's look, and the responder's state, equipped items and condition. |
| Post-combat comment, bored line, extension comment | The same, for the one speaker. |
| Game event comment | The same, with every candidate speaker described, because the server picks one. |

Actor rows (`actors.present`, `actors.nearby`) also get `busy` (in a scene),
`restrained`, `unconscious` (or in bleedout), `sleeping` and `hostile` (to the
player), each only when true.

## Readers

- `skyrim/ActorActivity`: posture (sitting, sleeping), occupied furniture,
  sneaking, weapon drawn, combat and its target, restrained, unconscious,
  bleedout, in a scene.
- `skyrim/VisibleGear`: the weapon or torch in each hand and the worn armor of
  the vanilla clothing slots, the player included. At most 8 items.

## Size

Lines without a player utterance carry at most 8 speakers, 16 present actors
(nearest first), 8 companions and the nearby actors a direct line lists. They
carry no skills, spells or full inventory. The server keeps a further character
budget for the prompt.

## Not covered

Combat barks, quest comments and Director lines send no observation.

## In-game checks still needed

Sitting, sleeping, furniture names, weapon drawn, sneaking, a combat target,
restrained and unconscious actors, an actor in a scene, the player's worn and
drawn gear (also as werewolf or vampire lord), and one Rechat, bored, companion
and event comment each.

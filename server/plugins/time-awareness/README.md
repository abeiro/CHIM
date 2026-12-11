# Time Awareness

Tells each NPC how long ago it last talked to the player, so a guard you
have not seen for months does not greet you as if you left this morning.
It is the chevo port of the old server's `ext/time_awareness` (2.0), and the
reference example of a chevo plugin.

```text
php bin/plugins.php scan
php bin/plugins.php enable time-awareness
php bin/worker.php plugin-events   # run by the supervisor; records each talk
```

## What it adds

A prompt section after the NPC's character description, for example:

```xml
<time_since_last_talk>
Lydia and Dragonborn last spoke 4 days ago.
</time_since_last_talk>
```

| Since | Says |
| --- | --- |
| First talk under 20 game minutes ago | "... talks to ... for the first time." |
| First talk under one game hour ago | "... spoke for the first time less than one hour ago." |
| Last talk under `min_hours` | nothing |
| Under 72 hours | "... last spoke N hours ago." |
| Under 15 days | "... last spoke N days ago." |
| Under 31 days | "a few weeks ago" |
| Under 366 days | "a few months ago" |
| Longer | "years ago" |

An NPC it has never seen talk gets nothing, so NPCs met before the
plugin was enabled are not told they are meeting the player for the first
time. Dialogue between two NPCs gets nothing either.

## Settings

| Name | Default | Meaning |
| --- | --- | --- |
| `min_hours` | 25 | Say nothing when the last talk was fewer game hours ago. |
| `language` | `en` | Language of the sentence: `en`, `es`, `de`, `fr` or `pl`. |

```text
php bin/plugins.php settings time-awareness min_hours=48 language='"es"'
```

## Data

Only `core_npc.plugins_data["time-awareness"]`, with the game time of the
first and the last talk (`first_gamets`, `last_gamets`). It follows saves and
loads with the NPC row. `uninstall time-awareness --delete-data` removes it.

## How it is built

- `TimeAwarenessPlugin::register()` adds the section with
  `promptSection()` (through the `dialogue.context.sections` hook) and
  listens to the deferred `dialogue.reply.completed` event.
- `lines()` reads the NPC's entry with `npcData()` and lets `TimeText` write
  the sentence; it runs while the game waits, so it does one small query.
- `recordTalk()` runs in the `plugin-events` worker and writes the entry
  with `setNpcData()`.

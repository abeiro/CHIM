# Core event catalogue

Status: the 14 core context event types chevo accepts today (`ContextEventType`,
`EventTypeRegistry::CORE`, extension API 1.15.0; the types unchanged since 1.5). From this spec on, the types and fields below are a
**stable API**: a minor chevo release may add types and optional fields, but never removes or
renames one.

Extensions see events through `game.event.received` (filter) and `game.event.recorded` (deferred),
and through `core()->events()->recent()` (built, API 1.5).

## Event shape

`game.event.recorded` gives a `GameEventRecordedEvent`:

| Field | Type | Meaning |
|---|---|---|
| `eventId` | int | The stored event |
| `playthroughId` | string | Its playthrough |
| `eventType` | string | A type below, or `ext.<id>.<name>` |
| `gamets` | int | Game time of the event: game days passed × 10,000,000. One game hour is about 416,667. |
| `charactersPresent` | array | Who took part, as stored: each entry has `character_id` (or `player`), `role` and `rid` |
| `locationId` | int or null | Where it happened |
| `payload` | array | The fields below. `text` is the line the prompt shows. |

`game.event.received` gives the raw request body the game posted, before it is checked
(`GameEventPayload::$event`, `type()`).

## Which hooks see which events

| Type | `game.event.received` | `game.event.recorded` |
|---|---|---|
| Game-recorded types posted to `/api/v1/context/event`: `ambient_dialogue`, `menu_dialogue`, `location`, `npc.action`, `player.action`, and every `ext.*` type | yes | yes |
| `time.skip` | yes (built, step 2): after the wait path has classified it | yes |
| Server-recorded types: `dialogue`, `book.read`, `memory.recall`, `bgl.thought`, `bgl.conversation`, `editor.event` | no | yes |
| `quest.objective_displayed` | no | yes (built, step 2) |
| `quest.journal` | no | no: a prompt section, not an event line |

Built in step 2 (API 1.5):

- `time.skip` reaches `game.event.received` too, after the wait path has classified it.
- `quest.objective_displayed` reaches `game.event.recorded`. Owner decision (2026-12-09): quest
  events are exposed to extensions. chevo's `ContextEventType` comment says so; the docblock of
  `QuestObjectiveIngress.php` still says no hook gets them, which is out of date.

## Core types

`recorded by` says who writes the event. A game-recorded type is posted by `chim.dll`. A
server-recorded type is written by chevo itself.

### `dialogue`

A line of a conversation with an NPC: what the player said and each part of an NPC reply. It needs
a `chain_id`, starts pending and counts once the game reports it was spoken. Recorded by: server.

| Field | Type | Meaning |
|---|---|---|
| `text` | string | What was said |
| `speaker_name` | string | Name to show for the speaker, when not the character's own |
| `listener_name` | string | Name to show for the listener |
| `mood` | string | Mood of an NPC reply |
| `emotion_intensity` | string | How strong the mood was |
| `gesture` | string | Gesture with an NPC reply |
| `lang` | string | Language of an NPC reply |

### `ambient_dialogue`

A line the game played without the player asking, such as a bark. Stored as already spoken.
Recorded by: game. Required: `text`. Role: `speaker`.

| Field | Type | Meaning |
|---|---|---|
| `text` | string | What was said |
| `topic` | string | The game topic of the line |

### `menu_dialogue`

One line of a conversation through the game's own dialogue menu. Stored as already spoken. Recorded
by: game. Required: `text`. Role: `speaker`.

| Field | Type | Meaning |
|---|---|---|
| `text` | string | What was said |

### `location`

The player changed location. Every field is optional. Recorded by: game.

| Field | Type | Meaning |
|---|---|---|
| `name` | string | Name of the new location |
| `location_rid` | string | Game hex id of the location |
| `cell_rid` | string | Game hex id of the cell |
| `interior` | boolean | Indoors |
| `hold` | string | The hold |
| `weather` | enum | The weather there |
| `description` | string | A sentence about the change, used when the place has no name |
| `text` | string | Prompt line; the server writes it when the game sends none |

Since extension API 1.14 the `game.event.recorded` payload of a `location` event also carries
`place`: `{parent, town, hold}`, each `{locationId, name}` from chevo's location catalog or null.
The game does not send it ([server-api.md](server-api.md#where-a-location-sits)).

### `npc.action`

Something an NPC did. With `action` = `items_transferred` or `equipment_changed` it is an item
transfer or a change of equipment. Recorded by: game. Required: `action`. Role: `actor`.

| Field | Type | Meaning |
|---|---|---|
| `action` | string | A short word, such as `draw_weapon` |
| `description` | string | A sentence; becomes `text` when none is sent |
| `target_name` | string | Kills, aimed spells, reanimations: the other side |
| `weapon` | string | Kills: weapon of the blow |
| `spell` | string | Spell of the killing blow or reanimation |
| `unarmed` | boolean | Kills: bare hands |
| `finisher` | boolean | Kills: a kill move |
| `foe` | enum `dragon`, `stronger` | Kills: a dragon, or a far stronger foe |
| `duration_game_hours` | number | Reanimations: how long the magic lasts |
| `direction` | enum `give`, `take` | Item transfers: which way |
| `items` | list | Item transfers and equipment changes: 1–32 items with a name and a count or an equipped flag |
| `text` | string | Prompt line |

### `player.action`

Something the player did. Recorded by: game. Required: `action`. Same fields as `npc.action`
without `direction` and `items`. Crimes arrive here with `action` = `crime`.

### `book.read`

The player read a book, note or letter. chevo records it after storing the book. The payload never
holds the book's text. Recorded by: server. Required: `title`. Role: `actor`.

| Field | Type | Meaning |
|---|---|---|
| `title` | string | Title |
| `book_id` | integer | The stored book |
| `kind` | string | Book, note or letter |
| `book_rid` | string | Game hex id of the book |
| `read_from` | enum `world`, `inventory` | Where it was read |
| `description` | string | A sentence about the read |
| `text` | string | Prompt line, written by the server |

### `time.skip`

Game time the player skipped by waiting or sleeping. Its `gamets` is the end of the skip. Recorded
by: game.

| Field | Type | Meaning |
|---|---|---|
| `cause` | enum `wait`, `sleep` | What made time pass |
| `hours` | number | Game hours that passed, 0 to 744 |
| `interrupted` | boolean | The wait or sleep was cut short |
| `text` | string | Prompt line |

### `memory.recall`

A long-term memory that came back to an NPC after its reply. Bookkeeping, never part of a history.
Recorded by: server. Role: `recaller`.

| Field | Type | Meaning |
|---|---|---|
| `memory_id` | integer | The memory |
| `text` | string | Its text |
| `memory_gamets` | integer | The game time it is about |
| `score` | number | How well it matched |

### `bgl.thought`

An inner thought Background Life gave an NPC while the player was away. Only that NPC sees it.
Recorded by: server. Role: `actor`.

| Field | Type | Meaning |
|---|---|---|
| `text` | string | Prompt line |
| `thought` | string | The thought |
| `run_id` | integer | The Background Life run |

### `bgl.conversation`

A conversation Background Life simulated between NPCs while the player was away. Only the NPCs who
talked have it. Recorded by: server. Role: `speaker`.

| Field | Type | Meaning |
|---|---|---|
| `text` | string | Prompt line: who talked, where, what they said |
| `summary` | string | One sentence on the topic |
| `conversation_id` | integer | The conversation row |

### `editor.event`

A note the NPC history editor wrote for the NPCs it names. Never summarized. Recorded by: server.
Role: `recipient`.

| Field | Type | Meaning |
|---|---|---|
| `text` | string | The note |

### `quest.objective_displayed`

The game showed the player a quest objective as new, completed or failed. Only the followers with
the player have it. Handed to `game.event.recorded` (built, API 1.5). Recorded by: game.

| Field | Type | Meaning |
|---|---|---|
| `plugin` | string | Plugin file of the quest, such as `skyrim.esm` |
| `baseid` | string | Quest FormID local to that plugin, 8 hex digits |
| `objective_index` | integer | 0–65535 |
| `instance_id` | integer | Quest instance |
| `state` | enum `displayed`, `completed`, `failed` | What happened |
| `quest_name` | string | Journal name, or empty |
| `objective_text` | string | The objective as the journal words it |
| `text` | string | Prompt line |

### `quest.journal`

The player's tracked quests as the followers hold them now. A prompt section, never a history line.
Not handed to extensions. Recorded by: game.

| Field | Type | Meaning |
|---|---|---|
| `complete` | boolean | False when the reading was cut at its bounds |
| `quests` | list | Tracked quests, each `{name, objectives}` |

## Extension event types

An extension declares its own types in the manifest `event_types`
([manifest.md](manifest.md#event-types)). The full type is `ext.<id>.<name>`.

- The game sends them with `CHIM_Functions.sendContextEvent` (built) or `CHIM_API.SendContextEvent`
  (built, step 3). PHP records them with `core()->recordEvent()` (built, API 1.5).
- `payload.text` is required. Other fields must be declared.
- NPCs within `[Context] ListenDistance` are added as witnesses with role `present`.
- The user can switch each type off with its `include_<name>` setting.
- A type of a disabled extension is refused with 400.
- `visible_to_npcs: false` keeps the event out of NPC prompts; it still reaches the hooks.

## Other changes extensions can follow

Not context events, but deferred hooks with their own payloads (built, API 1.8.0;
[server-api.md](server-api.md#new-deferred-hooks)):

| Hook | Fires when |
|---|---|
| `relationship.changed` | A relationship change settles: toward an NPC at once, toward the player once the game applied it |
| `playthrough.copied` | A playthrough copy is stored (`created`) or restored (`restored`) |
| `playthrough.deleted` | A save's playthrough is deleted |
| `core.action.completed` | Core stores the game's receipt for one of its own actions (API 1.7.2) |

The game half has its own events for spoken lines and menus (`CHIM_LineSpoken`, `CHIM_MenuOpened`,
`CHIM_MenuClosed`, game API level 1). They are mod events, not context events
([game-api.md](game-api.md#mod-events-built-step-3)).

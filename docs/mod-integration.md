# Integration for other mods

Papyrus functions in `CHIM_Functions` that other mods (such as `chim-ostim`) call to tell CHIM what
happens in the game. They are declared at the end of `papyrus/Source/CHIM_Functions.psc` and
implemented in `src/skyrim/Papyrus.cpp`.

`CHIM_API` ([extensions/game-api.md](extensions/game-api.md)) replaces these calls: `SendContextEvent`,
`RequestComment`, `SetMouthBusy` and `IsMouthBusy`. The names below stay as aliases that do the same work and
log one warning per game load ([aliases](extensions/game-api.md#aliases-and-deprecation)). From step 3
`setMouthBusy` also tells the server.

## Context events: `sendContextEvent`

```papyrus
bool function sendContextEvent(String eventType, Actor[] actors, String[] roles, String payloadJson) Global Native
```

Sends one `POST /api/v1/context/event` of a **server extension type**. The server stores it only when
an enabled chevo extension declares that type in `event_types` of its `extension.json` (see chevo's
`extensions/README.md`, "Context event types"); otherwise it answers 400 and the plugin logs
`context_event_failed`.

- `eventType`: `ext.<extension id>.<name>`; the id is lowercase words joined by hyphens, the name
  snake_case up to 32 characters. Core types (`npc.action`, `location`...) are refused here.
- `actors` / `roles`: same length, at most 16. Each actor goes to `characters_present` with its role.
  A `None` entry, or an actor that changed before the game thread read it, is skipped.
- Witnesses: every managed NPC within `[Context] ListenDistance` of the player that is not already
  listed is added with role `present`, the same audience as a spoken line (`ambient_dialogue`). The
  player's followers go to `party`.
- `payloadJson`: a JSON object, at most 16 KiB. `text` (the line the prompt shows) is required by the
  server; every other field must be declared by the extension.
- Papyrus keeps one copy of each string whatever its case, so `"actors"` or `"true"` written in a
  script may arrive as `"Actors"` or `TRUE`. The plugin therefore lowercases everything outside string
  values before parsing (so `TRUE`, `False`, `NULL` parse) and then every object key. String values
  keep their case. Keys must be snake_case anyway.
- Returns true when the event was queued for the game thread. False (logged as
  `papyrus_context_event_refused`) for an invalid argument or while no game is loaded. The server may
  still refuse a queued event.
- `gamets`, `gametm`, `playthrough_id` and `party` are filled by the plugin, as for its own events.

## Extension comments: `requestExtensionComment`

```papyrus
bool function requestExtensionComment(String eventType, Actor speaker, String detailsJson) Global Native
```

Asks `speaker` to say one unprompted line about an event of a server extension, such as an OStim
participant reacting to a new scene. The extension writes the prompt on the server
(`dialogue.extension_comment`, see chevo's `extensions/README.md`).

- `eventType` is `ext.<extension id>.<name>`, as for context events.
- `detailsJson` is a JSON object of at most 2 KiB, or `""`. Keys are lowercased as for
  `sendContextEvent`.
- On the game thread the line takes the single automatic comment place with a bored line's
  priority rules. It is skipped while push-to-talk, a fight, a speaking NPC, a narrator reply or
  another comment is going on. It is also skipped when `speaker` is not a registered NPC near the
  player, or is unconscious, asleep or in a game scene, or when the server does not report
  `extension_comments`. Skips are logged as `extension_comment_skipped`.
- The server can still skip it: no prompt from the extension, the unprompted-speech gap or other
  live dialogue. An admitted line is voiced and played like a companion comment.
- Returns true when the attempt was queued. False (logged as `papyrus_extension_comment_refused`)
  for an invalid argument or while no game is loaded.

## Busy mouth: `setMouthBusy` / `isMouthBusy`

```papyrus
function setMouthBusy(Actor npc, bool busy) Global Native
bool function isMouthBusy(Actor npc) Global Native
```

A mod marks an actor whose mouth an animation uses. While marked, an AI line of that actor waits
before it starts (after its audio is downloaded, before Rechat checks its exchange), polling every
250 ms. When the mark is cleared the line plays; when it is still marked after
`[Audio] MouthBusyWaitSeconds` (default 20, 0 = at once), or a stop, microphone hold or new load
arrives, the line is skipped and reported as `SKIPPED`, like any line that never played. Lines wait
one at a time, so other speakers wait behind it. The narrator never waits.

Marks belong to the load they were made in: loading a save forgets them, so a mod that never cleared
its mark cannot silence an NPC for good. The server is not told; phase 2 may tell it so it does not
choose a busy NPC to answer.

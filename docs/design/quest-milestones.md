# Quest milestones

Status: plugin side implemented 2026-11-30 (`features/quests/QuestMilestones`, plain-data rules in
`features/quests/QuestMilestoneWatch`). Not yet tested in game.

The server keeps lore that changes with the story (dynamic Oghma entries). It tells the plugin which quest
stages and actor deaths it cares about, and the plugin reports only those. Radiant and background quests
never leave the game: every other stage event ends at one hash lookup.

## Requests

- `GET /api/v1/quests/watch?playthrough_id=<uuid>&gamets=<int>` with `If-None-Match` when the plugin holds
  an ETag for the playthrough. Read at a compatible handshake while a game is played, after the
  activating `save/loaded` (or a new game's `save/created`) is answered 200, using that save's `gamets`,
  and after a `409 watch_stale`. There is no polling. Until the first 200 or 304 the watch is empty.
- `POST /api/v1/quests/progress`, type `live` (1 to 16 adds, no remove list) or `snapshot` (adds and
  removes, at most 512 items and 64 KiB per body; a larger difference is split into several bodies).

Forms are `{plugin, form_id}` exactly as `vanilla-decide` sends them: the file that first defines the
record and its local FormID as six upper-case hex digits (light plugins included).

## Behaviour

- Live: `TESQuestStageEvent` and the death event queue watched milestones that are not known and not
  yet sent in this load. The queue is sent 2 s after its first item, or at once when it holds 16.
- Snapshot: the first successful watch read after a load checks every watched stage with the game's
  `GetStageDone` (completed and stopped quests included) and every watched actor base with
  `GetDeadCount`. `done − known` is added, `known − done` removed, and nothing is sent when both are
  empty. Adds then count as known.
- Answers: `409 inactive_playthrough` / `inactive_session` drop the request; `409 watch_stale` reads
  the watch again and resends once; `503` retries once after 5 s; anything else is logged and dropped.
  The next load's snapshot repairs anything lost.
- `log_entry` is read from the player's quest log (`PlayerCharacter::questLog`): among the logged
  entries of that quest stage that have text, the lowest entry index whose conditions pass now, or
  `null`. An entry the game never wrote to the log cannot be seen, so it never counts. The list is read
  at its runtime offset on 1.6.1170 only (next to the objective array `QuestJournal` reads); on any
  other runtime `log_entry` is always `null`.
- Alias fills: a requested reference alias gives its reference's base form and display name. Location
  alias fills are not exposed by CommonLibSSE-NG and are left out.

Log lines start with `quest_watch_` and `quest_milestone_`.

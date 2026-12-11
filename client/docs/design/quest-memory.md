# Quest memory

What the player's followers learn of the quest journal (`src/features/quests/QuestMemory`). Server side:
chevo `managers/ContextManager/WIRE-CONTRACT.md`, "Quest events". The server must be updated first; an
older one refuses these events with a 400.

## Who learns it

Only followers: player teammates of a managed kind that are alive, loaded and within `[Context]
ListenDistance` of the player. They are sent in `party`; `characters_present` stays empty. Without one,
an objective change is not sent at all. The server switch `context.include.quest_progress` turns it off.

## Objective changes

Each change the player could notice (`ObjectiveTransition`: shown, completed, failed) is sent once per
objective instance and outcome in a load as `quest.objective_displayed`, with the quest's journal name and
the objective text as the journal words it, aliases filled in (`QuestJournal::objectiveText`). A change
whose journal row or text cannot be read without doubt is dropped and logged (`quest_memory_dropped`).

## Tracked quests

`quest.journal` carries the tracked quests and their open objectives (`QuestJournal::readActive`, the same
bounds as the direct-line journal reading). Every 5 s the player update compares the followers present;
the journal is read only when they changed (the same twice in a row) or something marked it: an objective
change, a quest stage, the journal menu closing, a new load. It is sent only when the reading or its
followers differ from the last one sent. When no follower is left, an empty reading ends the old one.

## Limits

- Skyrim SE 1.6.1170 only, as the rest of the journal reading.
- The journal's log entries (its prose) are not read: that needs the quest log offset and the engine's
  string loading, neither verified in game (see [quest-milestones](quest-milestones.md), "Before turning
  on ReadJournalEntry").
- A repeated radiant quest whose finished rows make the instance ambiguous is dropped, as for quest comments.

## In-game checks

1. With a follower: accept a quest, complete an objective. `chim.log` shows
   `context_event_queued event_type=quest.objective_displayed`; the server stores the journal's wording.
2. Without a follower: the same logs `quest_memory_dropped reason=no_followers` and nothing is sent.
3. Aliases (a radiant bounty or fetch quest): the text names the actual target and place.
4. Track and untrack a quest in the journal: `quest.journal` follows within about 10 s.
5. Dismiss the follower, wait 10 s: an empty `quest.journal` is sent.
6. Load an earlier save: later quest lines are gone from the follower's history.
7. Quest comments still fire as before.

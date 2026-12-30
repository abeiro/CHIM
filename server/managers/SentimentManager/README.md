# SentimentManager: sentiments

CHIM's sentiment system, ported from the sentiments proof of concept and on by default. Phase 1 learns
**NPC → player**. Phase 2 also learns **NPC → NPC** when `sentiments.npc_learning` is on (off by default), starting
from the NPCs' bio seeds (see [Bio seeds](#bio-seeds-npc--npc-start) and [Between NPCs](#between-npcs-phase-2)).
Feelings between NPCs do not reach the dialogue prompt or the NPC page as learned yet.

Each directed pair has a vector of 17 independent feelings, 0 to 100: Love, Affection, Desire, Trust, Respect,
Gratitude, Loyalty, Protectiveness, Admiration, Submission, Rivalry, Fear, Distrust, Resentment, Hate, Contempt
and Jealousy. A decision model scores how each piece of history moves every feeling; `SentimentClassifier`
turns the vector, plus explicit evidence, into labels such as "Close Ally", "Competitive Rival" or "Bedmate".

## Switches

| Setting | Scope | Default | Meaning |
| --- | --- | --- | --- |
| `sentiments.enabled` | Global, profile, NPC | on | The worker learns the NPC's feelings toward the player, and its labels reach the dialogue prompt. |
| `sentiments.connector_id` | Global | empty | Decision connector of the worker. Empty uses `llm.decisions_connector_id`; 0 is Off. A chat connector is never used. |
| `sentiments.npc_learning` | every | off | **Learn Between NPCs**: the worker also learns NPC → NPC pairs (see [Between NPCs](#between-npcs-phase-2)). A pair learns when it is on for either NPC. |

## Settings

Read by `SentimentParameters::forCharacter()` (the NPC's own value, else its profile's, NPC defaults, then Global) and
shown on the NPC page as **Effective settings**. They change no request body, so a recalculation after a change is
answered from the reply cache.

| Setting | Scope | Default | Meaning |
| --- | --- | --- | --- |
| `sentiments.reaction_strength` | every | 4.0 | Multiplier of the first interaction; later ones divide it by `sqrt(n + 1)`. New evaluations only; recalculate for the past. |
| `sentiments.npc_reaction_strength` | every | 6.0 | The same for feelings toward other NPCs (`SentimentParameters::forCharacter(..., $targetId)`, `towardNpc()`): NPCs meet less, so each interaction weighs more. The player's strength is unchanged. |
| `sentiments.min_reaction` | every | 0.9 | The multiplier never falls below this. New evaluations only. |
| `sentiments.fade_days` | every | 90 | In-game days to fade to zero without contact; 0 never fades. Applies at once (computed from the anchor). |
| `sentiments.prompt_min_feeling` | every | 15 | Feelings below this stay out of the prompt. |
| `sentiments.prompt_feelings` | every | 5 | Strongest feelings named in the prompt; 0 names only the labels. |
| `sentiments.evaluations_per_pass` | Global | 20 | Model requests of one NPC per worker run (cached answers do not count). |
| `sentiments.requests_per_hour` | Global | 200 | Model requests of the worker in any hour (rows of `decision.worker.sentiments` in `core_llm_request_log`), recalculations included; 0 = no limit. |
| `sentiments.backfill` | Global | `all` | Where an NPC never evaluated starts: `all` (whole history), `days` (the last `backfill_days`), `now`. |
| `sentiments.backfill_days` | Global | 30 | Days read with `backfill` = `days`. |
| `sentiments.npc_requests_per_hour` | Global | 60 | Model requests about feelings between NPCs in any hour (rows of `decision.worker.sentiments.npc`); they never take from `requests_per_hour`. 0 = no limit. |
| `sentiments.npc_backfill_days` | Global | 1 | In-game days before the newest event a pair learned for the first time starts reading; 0 starts from now. |

`SentimentParameters` also carries combat strength, combat recovery, the repeated-diary weight and the Hirer fade
(today the POC constants). To make one of them a setting, add the ConfigManager key, read it in `forCharacter()` and
list it in `settings.js`; `SentimentRules`, `SentimentEngine` and `classifier()` already take it from the object. A
threshold sensitivity slider would scale `SentimentClassifier::DEFAULT_THRESHOLDS` in `classifier()` the same way.

## Pieces

| Class | Role |
| --- | --- |
| `SentimentClassifier` | Labels from a vector and evidence records (the POC's `classifyWithStrength()`; its divergent `classify()` was not ported). Pure. |
| `SentimentRules` | Arithmetic: score deltas, reaction multiplier, combat, combat recovery, silence decay. Pure. |
| `SentimentQuestions` | The decision questions and states (the POC's texts) and reading the answers. |
| `SentimentEvaluator` | Asks `DecisionModelDriver::askMany()` with the decision reply cache in front. |
| `SentimentSources` | Turns one NPC's events and diary entries into ordered items, toward the player or (`forNpc()`) another NPC. |
| `SentimentEngine` | Advances the stored state item by item. |
| `SentimentParameters` | The tunable numbers of one NPC, from its settings, with the POC constants as defaults. |
| `SentimentManager` | Reads the current feelings for the prompt and the editor; the backfill start. |
| `SentimentRecalculation` | Estimates and queues a recalculation. |
| `SentimentSeeds` | Writes the NPC → NPC start states from bio seeds (`core_npc.sentiments`). |
| `SentimentReport` | Replays one NPC's history step by step and renders the detailed HTML report (script and editor). |
| `workers/Sentiments/SentimentWorker` | The `sentiments` background worker: NPC → player units, then NPC → NPC pairs. |

## What is read

All through CHIM DAOs, for the active playthrough only, after the pair's cursor:

- `ContextEventDAO::findSentimentSources()`: spoken `dialogue`, `menu_dialogue` and `bgl.conversation` lines
  the NPC said or heard, its `bgl.thought` events, and `npc.action` `combat_start` / `items_transferred` where it is
  actor or target. Barks, greetings, companion comments, pending or cancelled lines and short-lived events are left out.
- `RequestedDiaryDAO::findWrittenAfter()`: written `core_npc_diary` entries of every source (not the `core_memory` copies).
- The player's name as CHIM names the player (`SentimentManager::playerNamesFor()`, `PlayerName::forSave()`): the
  configured `player_name`, else the character name the game reported for that save. The generic words the DLL writes
  ("the player") count as a mention of the player and are replaced by that name, as `PlayerName::substitute()` does in
  prompts. While no name is known, only those words mark a diary or thought as being about the player.
- The NPC's name from `core_npc`.
- Game time in CHIM units: `WorldManager::GAMETS_PER_DAY` per in-game day (the POC read gamets as seconds).

Items:

| Item | Source | Model | Effect |
| --- | --- | --- | --- |
| chain | lines sharing `chain_id` with at least one NPC → player line | 17 scores + Enthralled | The NPC's lines to the player are judged together; the other lines are context only. |
| reflection | a diary entry or thought that names the player | 17 scores + 14 diary evidence questions | Private feelings; a reflection within one in-game day of the previous one counts half. Attitude labels need two consecutive entries. |
| combat | `combat_start`, NPC actor, player target | friendly or hostile | Hostile: +Distrust, Resentment, Hate, Contempt, −Trust and Foe evidence; friendly: +Rivalry. |
| transfer | trade or gold between the NPC and the player | none | Transactional evidence. |

A chain is evaluated only once its last line is at least 120 seconds old, so a running conversation is judged
whole. Feelings fade linearly to zero over `fade_days` (90) in-game days without contact (computed from the stored
anchor, so nothing is written while nothing happens).

An NPC never evaluated starts where `backfill` says. With `days` or `now` the worker stores a first snapshot at once,
with a zero vector and the cursor on the newest event at or before the start (`ContextEventDAO::findLatestEventAtOrBefore()`);
`state.start` keeps that point for recalculations.

## Bio seeds: NPC → NPC start

An NPC's bio seed (`core_npc.sentiments`, a `chim-sentiment-seed-1` document checked by
`NpcProfileValues::validateSentimentSeed()`) holds its authored start feelings toward other named NPCs. It never
names the player, so NPC → player feelings still start empty and are only learned. The bundled bios, CSV imports
and biography templates fill it.

`SentimentSeeds` turns each seed target into an NPC → NPC row (`target_kind = 'npc'`) of `core_npc_sentiment_snapshot`:

- **Used:** the 17-feeling vector, unchanged, as the engine anchor; the Context or History evidence records,
  unchanged and without a game time (so they never fade); the labels the classifier gives them with the NPC's
  thresholds; the relation text, the target's name and a digest of the target (in `state.seed`). Interactions start at 0.
- **Not used:** the note, best and worst texts (they stay in the seed), and every target whose name is not the
  canonical name of exactly one other NPC (compared without case): unknown, ambiguous and self names start nothing.

It runs when an NPC is registered (`npc.add`), in the active save, for the NPC's own seed and for every seed that
names it, while `sentiments.enabled` is on for the seed's NPC. A seed-only row is replaced when its target changes in
the seed and removed when the target leaves it. A snapshot must name a cursor, so the rows sit on the save's oldest
event: loading an older save keeps them, and a save with no event yet gets them at the next registration. A seed-only
row does not fade or change. Once the worker learns the pair (`state.learned`), the learned rows start from the seed
and a later seed change no longer replaces them (`SentimentSeeds::seedOnly()`).

The NPC → player worker, prompt, report and recalculation read and write only `target_kind = 'player'` rows, so they
never see these.

## Between NPCs (Phase 2)

With `sentiments.npc_learning` on for an NPC (its own setting, else its profile's, NPC defaults, then Global), each worker run, after the NPC → player units, learns NPC → NPC pairs with the same
engine, questions, labels and fade, and the source NPC's settings (`SentimentParameters::forCharacter()`).

- **Pairs.** A source NPC that spoke to a target NPC in the newest 3000 spoken lines
  (`ContextEventDAO::findNpcConversationPairs()`), and every pair learned before (`NpcSentimentDAO::learnedNpcPairs()`).
  A pair learns, both ways, when **either** NPC has `sentiments.npc_learning` on, set in Global, a profile or the NPC
  (`SentimentManager::npcLearningFor()`); each direction is its own pair. `sentiments.enabled` (the feelings toward
  the player) does not matter, so a profile can learn between NPCs without learning toward the player. There is no
  Global check before the pairs are read: with the switch off everywhere they are read and skipped.
- **Pending.** After the pair's cursor the source said a line to the target, they fought or traded
  (`ContextEventDAO::hasNpcPairSourceAfter()`), or the source wrote a diary entry or thought holding one of the target's
  names (`RequestedDiaryDAO::hasWrittenAfterNaming()`). A diary or thought alone does not start a pair.
- **Items.** `SentimentSources::forNpc()`: the source's lines to the target (a chain), its `combat_start` against the
  target, trades or gold between them, and diary entries and thoughts naming the target. The target is named only by a
  full name: its canonical name or an actor name, at least three letters, that no other NPC has
  (`NpcSentimentDAO::findMatchNames()`), as whole words without case. The player's generic words do not mark a text as
  being about another NPC; they are still written as the player's name.
- **Start.** A pair learned for the first time starts at the newest event at or before `npc_backfill_days` (1) before
  the save's newest event, so turning the switch on reads about one in-game day, not the whole history. When the pair
  has a seed row, the learned state keeps its feelings, evidence and `state.seed`, with the anchor moved to the start,
  so the seed has not faded for the time before learning began. A load that removes the learned rows goes back to the
  seed row and starts again from the backfill start. Snapshots are `target_kind = 'npc'` rows with `state.learned`.
- **Cost.** Requests are logged as `decision.worker.sentiments.npc` and limited by `npc_requests_per_hour` (60), apart
  from the player's budget; `evaluations_per_pass` and the reply cache apply as for the player. Locks and failure backoff
  use the unit name `sentiments.npc` with the key `source:target`.
- **Kinship.** The dialogue and diary/thought requests of a pair (never the player's, so their cached answers stay
  valid) carry one more choice, `npc_kinship` (`SentimentQuestions::kinshipQuestion()`): what the target is to the
  source (`parent`, `child`, `sibling`, `spouse`, `relative`) or `none`, the last choice and the default. It is strict:
  only a literal tie between these two characters, stated as fact or shown by unmistakable family address; figurative
  kinship (shield-brothers, brothers in arms, a faction or temple's brother/sister/father/mother/child, an elder's
  "child", pet names), relatives of others, questions, jokes, insults, hypotheticals, rumours and lies are `none`. One
  such answer adds a `Familial` evidence record with `kinship`; the classifier then names the label by it
  (`displayName` read from the NPC that feels it, `SentimentKinship::LABELS`: Adrianne's tie to her father, kinship
  `parent`, is "Child Of"; "Parent Of", "Sibling Of", "Spouse Of", "Relative Of"; the page, prompt and report show
  "Child Of (Familial)"). A `Familial` record already there,
  such as the bio seed's, is kept and only gains the kinship, so there is never a second one. The other direction is
  not written: each direction learns it from its own requests (a chain is judged with the other side's lines as
  context, so both usually see the same words), and writing into another pair's state would bypass its cursor, lock
  and recalculation. No request is added; existing pairs keep their state until new items or a recalculation, and
  since NPC request bodies changed, an NPC pair's recalculation or report asks the model again for items it had
  cached (within the NPC budget).
- **Family blocks romance** (`SentimentKinship`). A pair's tie is its own state's: a `Familial` record's `kinship`,
  else the bio seed's relation ("sister", "father": the target's role, so it gives the direction; "shield-brother"
  and other figurative words give none), else the text of a `Familial` record (no direction there, so a parent or
  child reads as `relative`), else `family` for a `Familial` record that names no tie. A pair whose own state knows
  nothing takes the other direction's tie, inverted (parent ↔ child), when it is read or evaluated; nothing is written
  into the other pair's state. A blood or family tie (parent, child, sibling, relative) keeps **Desire at 0**, when a
  reaction is applied (also in the answer that found the tie) and when the feelings are read, so Desire learned before
  the tie was known is not shown or used either; and it leaves out the romantic and sexual labels (Lover, Crush,
  Romantic Attachment, Secret Admirer, Bedmate, Shared Intimacy, Ex-Lover). Love stays, as family love. A spouse, and a
  `family` tie of unknown kind, block nothing. The bio seeds in `core_npc.sentiments` are also read directly
  (`SentimentManager::seedKinship()`, either direction), and a pair the worker starts learning without a seed row
  starts from its seed all the same (`SentimentSeeds::startOf()`): seed rows are written only on `npc.add`, so NPCs
  registered before the switches were on (or before their bio had a seed) would otherwise lose the seed and its tie;
  `npc.add` now writes them with either Sentiments or Learn Between NPCs on. A pair that learned before its seed was read (no
  `state.origin`) also recalculates (Recalculate, the script's `--write`) from its bio seed, and the Detailed Report
  shows where it starts ("Start: From the bio seed (relation: father): …"). An unclear tie blocks nothing: an unclear seed is not taken as a blood tie (or as a spouse). The page,
  prompt and report read the same: the Familial label is named by the tie ("Sibling Of (Familial)"), also when it is
  known only from the other direction; the page's `toward_npcs` rows carry `kinship`.
- **Game relationships** (`SentimentGameRelationships`). Without a bio seed for the other NPC, the game's own
  relationship records start the pair. Each `npc.add` sends the records of the actor's base (`npc.relationships`, see
  `../NpcRegistration/README.md`), kept in `core_npc.extended_data.relationships` and matched to the other NPC by its
  base record (`core_npc_actor.base_plugin`, `base_formid`) when read, so it may register later; the other NPC's own
  entry, inverted, counts too. Only a family association starts something: the tie from the label (Father → parent,
  Daughter → child, Wife → spouse, Cousin or Brother-in-Law → relative), a Familial evidence record and, with a rank of
  0 or more, warm feelings by rank (Love and Affection 45 at rank 0 up to 75 at rank 4 Lover; Trust, Loyalty and
  Protectiveness lower; never Desire). A negative rank keeps the tie and starts no feeling. Other records (Jarl and
  Steward, Boss and Employee, Courting) start nothing. The bio wins when it names the other NPC. It is the same start
  as a bio seed (`SentimentSeeds::startOf()`, `state.seed.source` "game"): learning, Recalculate, the script and the
  report ("Start: From the game's relationship record (rank 3) (relation: father)"), and the tie blocks romance as
  above. When a start is needed and an NPC of the pair has nothing stored, the game is asked
  (`npc.relationships.get` through notify-server, by the NPC's base record, else its reference): the DLL reads the
  records on its socket thread, so it answers while the game is paused or its window is in the background (the game
  thread stops then), whether or not the NPC is loaded. The report says when the game has not answered yet. The answer is stored like `npc.add`'s, so later reads work without the game. The worker starting a
  pair, Recalculate, the script and the report ask; page reads never do. A closed, busy or late game stores nothing (it
  is not taken as "no relationship"): the next start asks again, at most once a minute per NPC in one process.
  A Background Life talk between two known NPCs writes the start of the pair at once, in both directions, with the
  same switches as bio seeds (`SentimentSeeds::seedPair()`, called by the bgl-life worker after the talk is stored,
  outside its capture; no model call). A game-started row is seed-only: the bio seed sweep does not remove it, a bio
  seed that names the target replaces it, a changed game record refreshes it on the next talk, and learning takes it
  over like a bio seed row.
  The talk also teaches the pair: a `bgl.conversation` event marks both NPCs as speakers, so the pair candidates take
  it in both directions and the "something new" check needs only both NPCs present. Its lines come from the stored talk
  (`core_bgl_conversation`, joined by `payload.conversation_id`), each said by one NPC to the other, so each direction is
  evaluated once per talk on its own lines, with the other's as context; it spends the NPC -> NPC hourly budget. Older
  talks count as well, within the pair's backfill.
  `npc.add` still sends the records, as a fallback that also refreshes them.
- **Known tie in the requests.** When a pair's tie is known, its dialogue, diary/thought and combat requests carry
  `known_relationship` ("Lydia is Faendal's sibling (established earlier). Their warmth is family love: never read it
  as romantic or sexual desire."; a spouse or an unknown tie gets only the first sentence), so the model does not
  misread it. Requests toward the player never carry it. Only kin pairs' request bodies change, so only their cached
  answers are asked again.
- **Origin.** The first learned state also keeps what it started from in `state.origin` (the seed's anchor, evidence,
  interactions and `seed`), so a recalculation starts from it again (`SentimentWorker::pairStartState()`): from
  `state.start` with the origin, or, for a pair not learned yet, from the backfill start and its seed row.
- **Prompt.** See [Prompt](#prompt): learned feelings toward the NPCs of the scene.
- **UI, report, recalculation.** See [UI](#ui), [Recalculating](#recalculating) and [Detailed report](#detailed-report):
  the same routes per pair under `.../sentiments/{source}/npc/{target}/`.
- Reading vanilla relationship ranks from the game through `GameRpc` as a start for NPCs without a bio seed is parked.

## Storage

- `core_npc_sentiment_snapshot` (release baseline, mapped read-only by
  `AbstractNpcSentimentSnapshot`, written by `NpcSentimentDAO::append()`, read through `NpcSentiment`): one row per
  worker run that moved a pair, with the engine state, the vector, the labels and the cursor. The newest 50 rows of
  a pair are kept. `cursor_event_id` and `cursor_diary_id` cascade: a load that deletes newer events removes the
  snapshots built on them and the worker resumes from the newest surviving one. `target_kind` / `target_character_id`
  are also used by the seeded NPC → NPC rows.
- `core_npc_sentiment_recalculation` (release baseline, mapped read-only by
  `AbstractNpcSentimentRecalculation`, owned by `NpcSentimentRecalculationDAO`): one pending recalculation per pair,
  with its own engine state and progress. Its cursor columns are `ON DELETE SET NULL`: when a load removes them the
  worker starts the job over from `state.start`.
- `tmp_sentiment_decision_cache` (release baseline, owned by `SentimentDecisionCacheDAO`, not a `core_` table):
  checked answers keyed by the SHA-256 of the request body (model, state and questions), as the POC keyed its cache
  files. A hit makes no request, no `core_llm_request_log` row and no cost. The cache is permanent: entries never
  expire, and any change to the prompt or the model is a miss.

## Requests and cost

The worker spends at most `evaluations_per_pass` requests on one NPC per run and stays idle
(`hourly_request_budget_used`) once `requests_per_hour` rows were logged in the last hour; a unit stops mid-way
when the budget runs out and keeps its progress. Cached answers count for neither.

A cache miss goes through `DecisionModelDriver::askMany()`, which logs it in `core_llm_request_log` with purpose
`decision.worker.sentiments` (background priority in `ModelSlot`) and, since this change, the provider's usage:
`input_tokens`/`output_tokens` become `prompt_tokens`/`completion_tokens`/`total_tokens` and `cost` is stored, so the
usual CHIM cost views count it. Every other decision request now records its cost too. A request is limited by the
model's request cap (16 KB); the engine first drops context lines, then shortens the text.

## Prompt

For the player's line to an enabled NPC, `api/v1/dialogue/request.php` adds one private, ephemeral user message
(right after the existing attitude message) with the labels and the `prompt_feelings` (5) strongest feelings of at
least `prompt_min_feeling` (15), faded to the request's game time with the NPC's fade time. Nothing is added when the NPC has no snapshot or nothing to say.

With **Learn Between NPCs** on, a second private, ephemeral message (`SentimentManager::npcPromptBlock()`) gives the
answering NPC's learned feelings toward the NPC it answers and the other NPCs of the scene
(`sceneCharacterIds()`: the speaking NPC first, then the NPCs present), whoever speaks: the player or an NPC. To keep
the prompt short it names at most 3 NPCs (`PROMPT_NPC_TARGETS`) and per NPC its labels and at most
`min(prompt_feelings, 3)` feelings of at least `prompt_min_feeling`, faded like the player's, in one line each. Only
learned pairs count (a seed-only row is the bio's starting point, already in the bio), and only while the pair learns:
Learn Between NPCs on for either NPC (`SentimentManager::pairEnabled()`). Nothing is added when no pair has
anything to say.

## UI

`GET /edit/playthrough/{playthrough}/sentiments/{source}/player` (capability `player_sentiments`)
returns `enabled`, `settings` (the effective values), `recalculation` (a pending job's progress, or null),
`status` (`learned` or `none`), the vector, the labels without evidence text, the evaluation count and up to 12
earlier vectors, plus `fade` (`SentimentReport::fade()`): the vector and labels at the last evaluation (the last
interaction, with the player present) and now (the newest event of the save), the game time between them, the
share of the NPC's Fade Time it used (`faded_percent`) and `fade_days`. The card draws a faded feeling as a pale bar
of its old value behind the current one with "old→now", and a line with the time apart, the percentage and the old
labels when they differ. The NPC page shows it as **Feelings Toward The Player** in Sentiments. The same answer's
`toward_npcs` (each other NPC's newest row: target, relation, seeded, evaluations, vector and labels without evidence
text, plus `learned`, `enabled` (the pair learns now), `fade` as for the player for a learned pair, and its pending
`recalculation`) is shown below it as **Feelings Toward Others**, and `npc_learning` tells whether **Learn Between NPCs**
is on for this NPC. A seeded row is the bio's start and does not change; a learned one lists "old→now" for a faded feeling, the time
since they last met and how far it faded, with its own **Detailed Report** and **Recalculate** (capability
`npc_sentiments`: `.../sentiments/{source}/npc/{target}/report` and `.../recalculation`). The switch is
**Sentiments** in the NPC's General tab (Memory & Behaviour) and in Global and profile settings; the model
is **Sentiments Model** with the other decision connectors.

## Recalculating

From the UI: **Recalculate** on Feelings Toward The Player. `GET .../player-recalculation` (capability
`sentiments_recalculation`) counts the items a replay would evaluate without asking a model (an upper bound of its
requests) and the hourly budget left; the page asks for confirmation; `POST {"confirm": true}` queues the job and
`DELETE` cancels it, both same-origin with `X-Chim-Request: sentiments-recalculation`. The worker runs
jobs before ordinary units, from where the pair's history starts, with the current settings, within the same budget.
An NPC → NPC pair is recalculated the same way at `.../npc/{target}/recalculation` while it learns, from
`SentimentWorker::pairStartState()`, within the NPC budget (`npc_requests_per_hour`); its jobs run before the ordinary
pairs and a pair with a job is not learned the ordinary way meanwhile.
While a job waits its NPC is not evaluated the ordinary way and the old snapshots answer; when it catches up,
`NpcSentimentRecalculationDAO::finish()` replaces the snapshots with the result and deletes the job in one
transaction.

## Detailed report

**Detailed Report** on Feelings Toward The Player opens the step-by-step replay in a new browser tab.
`GET .../player-report` (capability `sentiments_report`) answers a self-contained HTML page (no script,
every text escaped, `Content-Security-Policy: default-src 'none'`). It replays from where the pair's history starts
with the NPC's current settings, answering **only from the reply cache** (`SentimentEvaluator` cache-only mode,
`SentimentNotCached`): it costs nothing and, with unchanged settings, ends where the learned feelings are. When the
cache lacks an answer the page stops there and `X-Chim-Sentiment-Uncached` counts what follows; the page then asks
whether to ask the model for it. `POST {"confirm": true}` (same-origin, `X-Chim-Request:
sentiments-report`) also asks the decision model, within the hourly budget and at most
`EntityEditor::REPORT_MAX_REQUESTS` (60) requests, and stores only the request log and the cache. The report of an
NPC → NPC pair (`.../npc/{target}/report`, **Detailed Report** on its line in Feelings Toward Others) replays the
pair's items from `pairStartState()` and asks within the NPC budget, logged as `decision.worker.sentiments.npc`.

Like the proof of concept's "before last silence decay" card, a complete replay shows **Fading Since The Last
Interaction**: each feeling at the last interaction beside its value now (faded to the newest event of the save with
the NPC's Fade Time), the difference, the time apart, how far the fade has gone and the labels then and now. A replay
that stopped early does not show it. `tests/sentiments-recalculate.php` prints the same "Now, … after the last
interaction" line.

## Recalculating from a shell

`php tests/sentiments-recalculate.php --from=<NPC> [--to=player|<NPC>]` replays a save from the start with the same
pieces and the same decision connector, prints and reports every step, and with `--write` replaces the stored
snapshots. `--to=<NPC name|character_id>` replays one NPC → NPC pair from `pairStartState()`, logs its requests as
NPC sentiments and, with `--write`, takes the pair's lock (`sentiments.npc:{source}`, unit target). See [tests/README.md](../../tests/README.md#sentiments-recalculatephp).

## Parked: vanilla relationships as a start

Not built. For a pair without a bio seed, the first time an NPC speaks to another NPC (typically in Multichat) the
server would ask the game, through `GameRpc`, for `GetRelationshipRank`, `GetFactionRank` of shared factions, `HasFamilyRelationship`,
`HasAssociation` (spouse, courting, sibling) and whether one is the other's follower, and turn them into a start
vector and evidence (for example rank 4 "Lover" → Love 60, Affection 50; rank 1 "Friend" → Affection 30, Trust 25;
rank −4 "Archnemesis" → Hate 60; family → `Familial` evidence; shared faction → `Colleague`). This needs a new
server route and a client change (a `GameRpc` method in the DLL) in the same PR.

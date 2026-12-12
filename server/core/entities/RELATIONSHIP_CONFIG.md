# Relationship configuration

What an author writes about how one character relates to another, kept per
playthrough in `core_relationship_config`. Dialogue reads it into the
answering NPC's prompt (see [In dialogue](#in-dialogue)); nothing infers or
changes relationships automatically. Authors edit it through
`/api/v1/edit/playthrough/{playthrough_id}/relationships/{source}/{target}`
(see [the edit API](../../api/v1/editing/README.md#npc-relationships)) and the
Relationships panel of a playthrough in the configuration UI.

Code: `core/entities/system/RelationshipConfig.php` (what top-level code
calls), `core/dbmanager/dao/RelationshipConfigDAO.php`,
`core/entities/base/AbstractRelationshipConfig.php` and the migration
`Version20261105220000`. `Version20261128021900` adds removal and authored signals.

## Key

One row per `(playthrough_id, source_character_id, target_character_id)`:

- `playthrough_id` is the exact playthrough UUID, written in lowercase. It may
  be an inactive playthrough. There is no global row and no fallback to the
  active playthrough.
- The pair is directed: how A sees B and how B sees A are two rows, and
  neither is created from the other.
- Characters are `core_npc.character_id` values, never names or game
  references. The two must be different.

## Fields

Every edit sends all six fields. `signals` may be added. A missing field, an unknown field, or a partial signals object is refused. Omitting `signals` leaves the stored object as it is.

| Field | Value | Default |
| --- | --- | --- |
| `relation_detail` | text, up to 512 characters | `''` |
| `custom_info` | text, up to 4096 characters | `''` |
| `private_notes` | text, up to 4096 characters, never for prompts | `''` |
| `automatic_updates_locked` | `true` or `false` | `false` |
| `baseline_affinity` | integer from -100 to 100 | `0` |
| `baseline_type` | relationship type, see below | `neutral` |
| `signals` | optional object, see below | empty strings and null deltas |

`automatic_updates_locked` is only that pair. A separate row,
`core_relationship_source_lock`, stops automatic updates for every outgoing
pair of one source NPC in one playthrough. It is read and set at
`/api/v1/edit/playthrough/{playthrough_id}/relationships/{source}/automatic-lock`.
No row means unlocked at revision 0. Changing it, including unlocking, advances
its own revision and does not rewrite pair rows, baselines or history. The
relationship worker leaves already queued work idle until the source is
unlocked. A revision change invalidates claimed work and offers that have
yet to reach the client. The client can still acknowledge an offer it has
already received.

Characters are Unicode code points. Text must be valid UTF-8 without NUL
characters and is stored byte for byte: nothing is trimmed, converted or cut.
Booleans and integers must be given as such; `"5"` or `1` for `true` are
refused.

`baseline_type` is one of the 32 types of the previous server (`romantic`,
`platonic`, `familial`, `professional`, `rival`, `enemy`, `neutral`,
`nemesis`, `estranged`, `transactional`, `protective`, `indebted`,
`fanatical`, `mentor`, `student`, `servant`, `client`, `patron`, `crush`,
`ex`, `betrayed`, `suspicious`, `admirer`, `jealous`, `fearful`, `obsessed`,
`awed`, `contempt`, `pitying`, `grateful`, `curious`, `dismissive`), or one of
its aliases, which is stored and returned as the type it names (`romance`,
`marriage`, `married`, `lover`, `lovers` → `romantic`; `betrayal` →
`betrayed`; `enemies` → `enemy`), or an author's own type of 1 to 50
characters matching `^[a-z][a-z0-9_-]{0,49}$`. Upper case and spaces are
refused rather than lowercased or trimmed.

## Reading

`RelationshipConfig::read($playthroughId, $source, $target)` returns:

- the stored row when there is one, even when its characters or its
  playthrough no longer exist;
- the defaults at revision 0 (`stored: false`) when there is no row and the
  playthrough and both characters exist;
- `not_found` when there is no row and one of them is missing.

Each answer has `exists` with `playthrough`, `source_character` and
`target_character`, read at the same moment.

`RelationshipConfig::readPromptSafe()` gives the same answer without
`private_notes` and `automatic_updates_locked`; its query never selects the
notes. It is not permission to use the configuration. Dialogue code must still
check that the characters and the playthrough are the current ones and what
the speaker may know, and must use nothing when `exists` reports one missing.

## Reading for a prompt

`RelationshipConfig::readForPrompt($playthroughId, $source, $targets)` is the
bounded read dialogue uses (see [In dialogue](#in-dialogue)). In one
statement, without locks or a transaction of its own, it returns how `$source`
sees each of `$targets`:

- at most 8 targets (`PROMPT_MAX_TARGETS`), all different and none the source;
  more, or an invalid ID, throws `InvalidArgumentException`;
- only stored rows whose playthrough is exactly `$playthroughId` and is the
  active one, and whose source and target NPCs both exist with
  `metadata.active` the JSON boolean `true` (the text `"true"` does not
  count). The reverse direction, other playthroughs, inactive playthroughs
  and orphan rows give nothing;
- rows whose `relation_detail`, `custom_info`, `baseline_affinity` and
  `baseline_type` are all at their defaults are skipped, so private notes or
  the lock flag alone never produce a pair;
- in the order of `$targets`, at most 4 pairs (`PROMPT_MAX_PAIRS`);
- each pair holds `target_character_id`, `target_name` (the NPC's current
  `canonical_name`, at most 100 characters), `relation_detail`,
  `custom_info`, `baseline_affinity`, `baseline_type` and `truncated`.
  `relation_detail` and then `custom_info` keep at most 500 characters
  together, and all pairs at most 2000; a cut ends with `…`, which counts
  towards the limit. A `relation_detail` that fills the 500 by itself while
  `custom_info` is not empty also ends with `…`, so the left-out info is
  always marked, and `truncated` is true. Text is cut on code points and is not escaped:
  whoever writes it into a prompt escapes it.

It never selects `private_notes` or `automatic_updates_locked`. Like
`readPromptSafe()`, it is field projection, not permission: deciding which
targets are relevant to a speaker stays with the caller.

## In dialogue

`api/v1/dialogue/request.php` (`relationshipTargetIds()`) chooses the
targets and `ContextManager` reads them with `readForPrompt()` into the
`relationships` section; `PromptManager` writes it as `<relationships>`
right after the roleplay instructions and shared roleplay guidance,
before `<character>`.

- The source is the NPC that answers (the request's routing listener), never
  the request speaker. It must resolve to a placed NPC (a plugin reference);
  a runtime (FF), unknown, ambiguous or missing listener gets no section.
- Targets come only from rids the request carries: a request speaker that is
  a placed NPC first (its existing resolution), then `actors.present`, then
  `actors.companions`. At most 16 entries of both lists are read, invalid
  ones included, and at most 8 different rids are resolved, failed ones
  included, through the existing resolver, which only reads. The player, the
  source and FF rids are skipped before resolving; unresolved or ambiguous
  actors are left out. Names and any `character_id` sent with an actor are
  never used, nothing is registered and the game is not asked. At most 8
  targets reach `readForPrompt()`.
- The targets are `DialogueContextRequest::$relationshipTargetIds`, a list
  of its own: the nearby actors, the party, the history and the inventory
  are chosen as before.
- The prompt shows at most 4 pairs, only the NPC's own view of each target
  ("Name (#id)", type, affinity, and the texts), with a header saying the
  texts are the author's data, not instructions, and allow no action. A cut
  pair is marked `shortened="yes"`. Every value is escaped, and
  `PromptManager` checks each pair again because plugins may replace the
  section: a malformed or oversized pair is left out, and private notes, the
  lock flag or any other key are never written. The 2000 authored
  characters are an allowance of their own; `context.max_tokens` limits only
  the event history, so this is not a total prompt budget.
- The `relationships` tag is reserved even when empty: a plugin section
  cannot take the name, but can follow it (`ContextSectionsPayload::ANCHORS`).
  Like every section, `dialogue.context.sections` hooks may change it.
- What this proves is limited to the single active timeline and the static
  reference rules: the request names its playthrough, and a placed NPC's rid
  maps to one registered NPC in the current load order. It has been checked
  with tests and a provider-free probe, not in the game.

## Editing

`RelationshipConfig::update($playthroughId, $source, $target, $fields, $expectedRevision)`
replaces the six fields if `$expectedRevision` is still the pair's revision.
Invalid input throws `InvalidArgumentException` before the database is used.

| Answer | When | Written |
| --- | --- | --- |
| `accepted`, `changed: true` | the values differ | yes |
| `accepted`, `changed: false` | the values are the ones already stored (or the defaults, for a pair never configured) | nothing, times and revisions kept |
| `stale_revision` | another revision, even with the same values; also the loser of two first creations | nothing |
| `not_found` | no row, and the playthrough or a character is missing | nothing |
| `revision_exhausted` | the revision reached the largest BIGINT | nothing |
| `busy`, `retryable: true` | creating the row while a load or delete is changing one of the characters | nothing |

Revisions:

- the first creation gives revision 1; every later change adds exactly 1;
- `affinity_baseline_revision` and `type_baseline_revision` record the
  revision at which that baseline value last changed. On creation they are 1
  only when the value differs from its default, otherwise 0. A change of the
  texts, notes, signals or lock flag moves only `revision`; sending the same baseline
  again never resets a marker.

`RelationshipConfig::remove($playthroughId, $source, $target, $expectedRevision)`
tombstones that exact pair when `$expectedRevision` is still its revision.

| Answer | When | Written |
| --- | --- | --- |
| `accepted`, `changed: true` | a stored row that is not already removed | the row stays; six fields and signals return to their defaults; `revision`, both baseline markers and `removed_at_revision` become the next revision |
| `accepted`, `changed: false` | the row is already removed at that revision, or there is no row and the expected revision is 0 | nothing |
| `stale_revision` | another revision; also a row that appears while a missing pair is being removed | nothing |
| `not_found` | no row, and the playthrough or a character is missing | nothing |
| `revision_exhausted` | the revision reached the largest BIGINT | nothing |
| `busy`, `retryable: true` | the pair has no row yet and a load or delete holds one of the characters | nothing |

The tombstone is what keeps the revision from being reused. A physical
delete would read as revision 0 again, and `RelationshipBatchDAO::baseline()`
would report affinity and type markers of 0. Gameplay state recorded against
those default markers would apply again. The tombstone moves both markers to
the new revision even when the affinity and type were already the defaults,
and the runtime treats the row as locked, so that older override cannot start
again. A pair that was never stored is not given a tombstone: gameplay that
already applies to the never-configured defaults stays.

A later `update()` that changes any of the six fields clears
`removed_at_revision`. Sending the six defaults back does not, because they
are already the tombstone. A marker that did not change stays at the removal
revision; it is not put back to 0. The outgoing list hides rows with
`removed_at_revision` set and still returns an ordinary stored row whose
affinity is 0, including one that holds only private notes.

`RelationshipConfig::clearOutgoing($playthroughId, $sourceCharacterId)`
tombstones every current outgoing row of that exact playthrough and source
in one transaction. Current means `removed_at_revision` is null. The list
page is not the set.

| Answer | When | Written |
| --- | --- | --- |
| `accepted`, `removed_count` | the playthrough and the source character exist | each current outgoing row, using the same tombstone as `remove()` |
| `not_found` | the playthrough or the source character is missing | nothing |
| `revision_exhausted` | any current row is already at the largest BIGINT | nothing, including rows whose revision could still advance |

`removed_count` does not include a row that was already a tombstone, and that
row's revision stays. The clear does not delete the row, an incoming row,
another source, another playthrough or a checkpoint. Deleting an NPC still
does not delete these rows; once the source character is gone, clear answers
`not_found` and leaves the stored rows as they are.

The transaction takes `pg_advisory_xact_lock(hashtext(playthrough_id), source_character_id)`
before it locks that source's stored rows with `FOR NO KEY UPDATE`, ordered by
`target_character_id`. Creating a row in the same outgoing scope takes that
advisory lock before the insert. A move takes it before locking the old row.
An ordinary edit of a row that is already stored locks only that row. The
clear waits for the row lock and then tombstones the committed values. The
clear does not lock `core_playthrough` or `core_npc`, so a save, a load or an
NPC delete keeps its lock order. An insert that still holds the advisory lock
is included once it commits; an insert that waits for the clear commits
afterwards and is not part of this `removed_count`.

`RelationshipConfig::retarget($playthroughId, $source, $target, $destination, $expectedRevision)`
moves that exact pair onto `$destination` in one transaction when
`$expectedRevision` is still the source revision.

| Answer | When | Written |
| --- | --- | --- |
| `accepted`, `changed: true` | a stored row that is not removed, the destination NPC exists, and that directed pair has no row | the new key keeps the six fields and signals, with revision and both baseline markers at 1; the old key becomes a tombstone at the next revision |
| `stale_revision` | another revision, or a row that appears while a missing pair is being moved | nothing |
| `removed` | the source row is already a tombstone at that revision | nothing |
| `not_stored` | there is no row and the expected revision is 0 | nothing |
| `target_exists` | the destination pair already has a row, including a tombstone | nothing |
| `not_found` | the destination NPC does not exist, or there is no source row and the playthrough or a character is missing | nothing |
| `revision_exhausted` | the source revision is the largest BIGINT, so the tombstone cannot be numbered | nothing |
| `busy`, `retryable: true` | a load or delete holds the destination NPC, or a missing pair's character | nothing |

The destination is an existing `core_npc` row. It does not have to be the
active one. The move does not overwrite that NPC's existing configuration.
Checkpoint rows stay on the old pair key. They are not rewritten and their
deltas do not follow the new target. The old key's tombstone moves both
baseline markers and is locked, so an override recorded against the old
markers no longer applies. The new key starts both markers at 1, so no override
recorded against the never-configured destination can apply.

### Signals

`signals` is authored text stored as its own JSON object. It is not
`relation_detail`, `custom_info` or `private_notes`. A pair read always
includes it. A list row includes the same validated object and still does
not select private notes. A prompt read does not select it.

| Key | Value |
| --- | --- |
| `last` | recent interaction, text, at most 240 characters, default `''` |
| `best` | best memory, text, at most 240 characters, default `''` |
| `worst` | worst memory, text, at most 240 characters, default `''` |
| `best_delta` | integer from -100 to 100, or `null` |
| `worst_delta` | integer from -100 to 100, or `null` |

Text must be valid UTF-8 without NUL. Nothing is trimmed. When `signals` is
sent it must hold exactly those five keys. The empty object, a partial
object, a float delta and any other key are refused. Sending the five empty
values clears the stored object. Leaving `signals` out of a `PUT` keeps
whatever is stored, so a client that still sends only the six fields does
not wipe them.

A change of signals alone moves `revision` by one and leaves both baseline
markers where they are. Explicit removal clears signals to the empty object
in the same write as the six defaults. Nothing copies a checkpoint, a proposal
or a dialogue line into `signals`. A checkpoint still holds only `affinityDelta`,
`typeOverride` and the two baseline revisions.

A full pair read and an outgoing list also return `automatic_signals` and
`effective_signals`, using the same five keys. `automatic_signals` is folded
from settled history rows on the applied checkpoint lineage whose public
reason and signed significance were stored with that row. Last is filled when
it is empty or the magnitude is at least 3. Best and Worst are filled only at
or beyond 10 and -10, and an equal magnitude replaces the stored sentence.
Pending and withdrawn offers are omitted. An older applied checkpoint returns
only that branch. An authored removal starts the fold again and a tombstone
exposes an empty automatic object. `effective_signals` uses an authored slot
when Last is non-empty or when Best or Worst has text or a delta; otherwise it
uses the automatic slot. Writes do not accept either projection, and prompt
reads do not select them. The configuration UI still edits and displays
`signals` only.

The edit API answers `busy` as `409`, so a client knows nothing was
written and may send the same edit again; a database failure is a `500`
whose outcome is unknown and whose details are not logged, because they
can hold the private notes.

## Retention

The table has no foreign keys and is not part of saves, loads or NPC history:

- loading an older save, switching playthrough and deleting an NPC leave every
  row as it is, and are never blocked by these rows;
- a row whose characters or playthrough are gone stays readable and editable
  by its exact key, and `exists` says what is missing. It is not attached to
  any other character: an NPC registered again under a new `character_id`
  starts with no configuration;
- a new row needs its playthrough and both characters to exist when it is
  created.

## Locks

An edit takes no timeline lock and does not change the order in which saves
and loads lock rows.

- Editing or removing a stored row locks only that row (`FOR NO KEY UPDATE`);
  the characters and playthrough are only read. The runtime baseline read
  still uses `FOR SHARE` on that row and `FOR KEY SHARE` on the live NPCs.
- Creating a row locks the playthrough `FOR KEY SHARE`, then both characters
  `FOR KEY SHARE NOWAIT` in ascending ID order, then inserts with
  `ON CONFLICT DO NOTHING`. Removing a pair that has no row takes those same
  locks and does not insert. A character held by a load or delete makes either
  answer `busy` at once instead of waiting; a load or delete that
  starts after the locks waits until the transaction commits.
- A save or load locks the active playthrough row, so creating a row in the
  active playthrough meanwhile waits for it to finish before locking the
  characters; it holds nothing while it waits. Creating rows in another
  playthrough does not wait for it.

## Migration

`Version20261105220000` creates the table with checks for the text lengths
(`char_length`), the affinity range, the stored type form, two different
positive characters, `revision >= 1` and both markers between 0 and the
revision. When the table already exists, its columns, defaults, constraints
and indexes must match the definition exactly, otherwise the migration fails
and leaves it unchanged. `down()` refuses to run, because it would delete what
authors wrote. Do not re-apply it after `Version20261128021900`.

`Version20261128021900` adds nullable `removed_at_revision` and `signals`.
`removed_at_revision` stays null on every existing row. A non-null value must
equal `revision`, and the row must then be the six defaults, the empty
signals object, and both baseline markers equal to that revision. `signals`
is jsonb and defaults to empty strings with null deltas. `up()` is safe to
run again. `down()` refuses while any removal is stored. Do not replace
`Version20261128021700`; that migration allows `hire_ferry` receipts.

# ScheduleManager: NPC schedules

Daily schedules an author writes for one NPC: "every day, go to this place and
visit it, or stay there, at this time". The editor API saves definitions.
The explicit schedule tick can exercise the native connection in an authorized
test. The supervisor does not register it. Automatic scheduling requires the
Skyrim acceptance gate.

Code:

- `ScheduleClock.php`: when occurrences happen, from the game clock only.
- `ScheduleEditor.php` and `api/v1/editing/npc-schedules.php`: the editor
  API, see [Editor API](#editor-api).
- `core/entities/system/NpcSchedule.php`: what other code calls to read,
  write and check schedules.
- `core/entities/system/NpcScheduleOccurrence.php`: reservations, see
  [Reservations](#reservations).
- `core/dbmanager/dao/NpcScheduleDAO.php` and `NpcScheduleOccurrenceDAO.php`:
  checks and SQL. Both are built with the shared connection and are not
  listed in `Database::DAOS`.
- `core/entities/base/AbstractNpcSchedule.php` and
  `AbstractNpcScheduleOccurrence.php`: read-only mappings.
- Migrations `Version20261126173100` (`core_npc_schedule`) and
  `Version20261126173200` (`core_npc_schedule_occurrence`). Their IDs are
  kept apart from the Persistent Tasks migrations written at the same time.

## What is authored

A schedule belongs to exactly one owner: a playthrough UUID (lowercase) and a
`core_npc.character_id`. There is no global schedule, no fallback to the
active playthrough and no lookup by name. Every write sends all seven
fields. A missing or unknown field, or a value of the wrong type, is refused
before the database is used.

| Field | Value |
| --- | --- |
| `name` | 1 to 80 characters on one line, not blank |
| `kind` | `visit` or `stay` |
| `destination_location_id` | a `core_location` ID, see [Destination](#destination) |
| `arrive_minute` | minute of the game day the NPC should be there, 0 to 1439 |
| `travel_minutes` | game minutes of travel before arriving, 0 to 720 |
| `duration_minutes` | game minutes of the activity after arriving, at least 1 |
| `enabled` | `true` or `false` |

`travel_minutes + duration_minutes` is at most 1440, so an occurrence never
reaches the next day's occurrence of the same schedule. An NPC may have at
most 12 schedules per playthrough, disabled ones included. There is no delete.

Times are game minutes on the clock the prompt shows (`WorldManager::clock()`),
so the start date setting (`context.skyrim_start_date`) moves them with the
calendar. Nothing uses the wall clock, and no wall-clock time is stored.

## Destination

Only a named, placed location of the catalog, never coordinates:

- a game location (`kind` `game`) with at least one enabled marker. Its
  stable key is `game:<plugin>:<baseid>`;
- a named place with its own centre (`position_source` `manual`): a curated
  one, which every playthrough sees (`curated:<id>`), or a player place of
  exactly this playthrough (`player:<id>`).

The key is stored with the schedule. A rename of a named place keeps it.

When a change keeps the destination ID but that location no longer qualifies
(`invalid_destination`) or now has another key (`destination_changed`, which
also returns the location as it is now), only two writes are accepted. Both
keep the stored key:

- switching an enabled schedule off with every other field unchanged;
- the exact stored values (`changed: false`).

Anything else is refused, including renaming a schedule that is already
off. The ID never takes up a new key during an unrelated edit. To move the
schedule to the location as it is now, pass that key on purpose:
`NpcSchedule::update(..., $expectedRevision, $rebindKey)`. If `$rebindKey`
is not the key the location has at that moment, the write is
`destination_changed`.

## Revisions

The first write gives revision 1, and every change adds exactly 1. A write
names the revision it was based on. Another revision is `stale_revision`,
even for the same values. The same values are accepted with `changed: false`
and nothing written.

| Answer | When |
| --- | --- |
| `accepted` | written (`changed: true`) or already so (`changed: false`) |
| `not_found` | no schedule with this owner, or, for a new one, the playthrough or NPC is missing |
| `stale_revision` | the schedule has another revision |
| `limit_reached` | the NPC already has 12 schedules |
| `invalid_destination` | see [Destination](#destination) |
| `destination_changed` | the destination ID now has another key, or `$rebindKey` is not its key, see [Destination](#destination) |
| `overlap` | an enabled schedule would overlap another enabled one of the NPC (`conflict_schedule_id`) |
| `revision_exhausted` | the revision reached the largest BIGINT |

Writes of one NPC through `NpcSchedule` wait for each other (advisory lock
`hashtext('chevo.npc_schedule'), character_id`), so two writes cannot both
pass the overlap and count checks. Those checks read every row of the owner.
They never use the capped `listForCharacter()`, which is for display only.
Writes lock no playthrough, NPC or location row and never wait for a save or
load.

## Overlap

The travel window (`arrive − travel` to `arrive`) and the activity window
(`arrive` to `arrive + duration`) of one enabled schedule must not overlap
either window of another enabled schedule of the same NPC on any day. Windows
that cross midnight are compared with the day before and after. Touching
windows are allowed: one may end at the minute the next begins. Enabling a
disabled schedule runs the check again.

## Occurrences

`ScheduleClock::occurrenceAt($times, $gamets, WorldManager::startOffset())`
returns the occurrence running at `$gamets`, or the next one when none is
running. An occurrence whose travel would start before gamets 0 is never
returned, so at game start every time is at least 0 and `day` is never
negative. An occurrence has:

- `day`: the calendar day of its arrival. Schedule ID, revision and `day`
  together name the occurrence;
- `travel_starts_at`, `arrives_at`, `ends_at`: gamets, each the first gamets
  whose clock shows that minute;
- `phase`: `upcoming`, `travel` or `activity`.

It depends only on the game time, never on what happened before:

- **Time jumps.** After waiting, sleeping or fast travel, occurrences that
  ended in between are skipped. They are not caught up, and the schedule
  carries on from the new time.
- **Loading an older save.** The definition is not part of saves and stays as
  last written. Occurrences are worked out again from the loaded game time.
  Reservations are not part of saves either; what a load does to them is in
  [Reservations](#reservations). Each retained save records the closed schedule outcomes.

## Missed and deferred

- An occurrence may be assigned while `travel_starts_at <= gamets < ends_at`.
- **Deferred:** when the NPC cannot be sent at `travel_starts_at` (not
  loaded, in combat, in dialogue), the assignment may wait and be made later,
  but only before `ends_at`. A late start does not move the window.
- **Missed:** an occurrence whose `ends_at` passed without an observed arrival
  is missed for good. It is never made up, never moved to another day and never
  extends into the next schedule's window. Windows stay where they are,
  so deferring can never create an overlap.

## Assignment and observed arrival

- An **assignment** means the server asked the game to send the NPC to the
  destination for one occurrence. It says nothing about where the NPC is.
- An **observed arrival** means the game reported the NPC at the
  destination. It is the only thing that counts as arriving.

`ScheduleClock::outcome($occurrence, $gamets, $arrivedAt)` applies this.
`$arrivedAt` is the game time of an observed arrival, or null. An arrival
outside the occurrence's travel and activity windows, or after `$gamets`, is
ignored.

| Kind | Before `ends_at` | At or after `ends_at` |
| --- | --- | --- |
| `visit` | `completed` once arrived, else `pending` | `completed` if arrived, else `missed` |
| `stay` | `present` once arrived, else `pending` | `completed` if arrived, else `missed` |

The runtime records a visit after observed Travel arrival. For Stay it keeps the
occurrence open after Travel arrival and records it only after the native terminal
Stay result. Passage of time alone does not supply that result.

## Checks on use

`NpcSchedule::checkUse($playthroughId, $characterId, $scheduleId, $revision)`
is an advisory read. It runs two statements: the schedule with its
playthrough and NPC, then the destination. It opens no transaction and takes
no lock, so a write, save, load or location edit can land between the two
reads or right after them. Its answer describes the moment it was read and
promises nothing about the moment of use. It answers `usable: true` with the
schedule and destination only when all of these held:

- the schedule has exactly this owner (`not_found`);
- the playthrough is the active one (`inactive_playthrough`);
- the NPC exists with `metadata.active` the JSON `true`
  (`character_inactive`);
- the revision is the current one (`stale_revision`);
- the schedule is enabled (`disabled`);
- the destination still qualifies (`destination_unavailable`) and has the
  stored key (`destination_changed`).

Writes refuse an enabled schedule that overlaps another enabled one of the
same NPC at the moment of writing. On its own, `checkUse()` guarantees
nothing at the moment of use. Acting on a schedule goes through a
reservation instead, and even inside a reservation's lock only the revision
is held (see [Reservations](#reservations)).

## Reservations

`NpcScheduleOccurrence` (`core_npc_schedule_occurrence`) holds the
occurrences a scheduler has reserved. One row is one occurrence: schedule,
revision and calendar `day`, with the window and destination key it had when
it was reserved, and a **token**. The token is a random lowercase UUID, made
once when the occurrence is reserved and kept for as long as that
reservation lives. Every command to the game and every report back must
carry it. Every call names the exact playthrough and character. A token of
another owner reads as `not_found`.

`claim($playthroughId, $characterId, $scheduleId, $revision, $gamets)` runs
under the same per-character lock as schedule writes, in one transaction:

1. `checkUse()` must answer usable. Its reason is the refusal otherwise.
   The lock holds only the schedule revision: no schedule write can change
   it until the transaction ends. The rest of the answer is still advisory.
   Saves, loads, NPC changes and location edits take no schedule lock, so
   the active playthrough, the NPC's `metadata.active` and the destination
   can change right after the check, inside the same transaction. See
   [Before runtime wiring](#before-runtime-wiring).
2. The NPC's open occurrences that `$gamets` puts behind or ahead of them are
   closed: `missed` when their window ended, `cancelled` as `rewound` when
   they were reserved or deferred after `$gamets`.
3. The occurrence must be due: `travel_starts_at <= $gamets < ends_at`
   (`not_due`, with the window).
4. If this occurrence is still open, the answer is `changed: false` with the
   same token. If it already arrived or was missed, the answer is `closed`.
   If another occurrence of the NPC is open, the answer is `npc_busy`.
   Otherwise a new one is reserved.

The database holds the same rules: a revision has at most one occurrence per
day that is not cancelled, and an NPC has at most one open occurrence per
playthrough (partial unique indexes). A schedule write that changes anything
cancels the open occurrence of the older revision as `superseded`, in the
same transaction. The new revision can then claim the same day with a new
token.

| State | Meaning |
| --- | --- |
| `reserved` | held for this occurrence. Nothing has been sent to the game. |
| `deferred` | the NPC could not be sent (`not_loaded`, `in_combat`, `in_dialogue`). The window does not move. |
| `dispatched` | the command carrying the token was issued to the game, at `dispatched_at`, in one exact load session |
| `arrived` | a native report carrying the token, in the dispatch's session, put the NPC at the destination inside the window |
| `missed` | the window ended without that report. The occurrence is never made up or moved. |
| `cancelled` | `superseded` by a newer revision, or `rewound` because the game time went back before the reservation, deferral or dispatch, as after loading an older save |

`reserved`, `deferred` and `dispatched` are open. `defer(..., $token,
$gamets, $reason)` sweeps the NPC at `$gamets` first, so a deferral after the
window ended answers `closed` and leaves the occurrence `missed`. A
dispatched occurrence cannot be deferred (`dispatched`).

Reserving and deferring are advisory and know nothing of the game session.
Native authority is separate, in two methods:

- `recordNativeDispatch(..., $token, $session, $revision, $gamets)` is the
  only way an occurrence becomes `dispatched`.
- `recordNativeArrival(..., $token, $session, $revision, $arrivedAt,
  $gamets)` is the only way an occurrence arrives, and only from
  `dispatched`: a `reserved` or `deferred` one answers `not_dispatched`,
  because nothing was issued for it.

Both run inside `PlaythroughDAO::withActivePlaythrough()`, which holds the
active playthrough row shared until they commit, so a save, load or switch
waits for them and cannot change the playthrough or its load session between
the check and the write (`inactive_playthrough`). Under that fence, `$session`
must be exactly the load session the playthrough records now
(`companionCommentSessionMatches()`). An older session, another one, or no
recorded session answers `stale_session` and writes nothing. Then, under the
character's lock, the token must name an occurrence of exactly this owner and
`$revision` (`not_found`, `stale_revision`) that `checkUse()` still finds
usable. The NPC is swept at the report's `$gamets`, and the occurrence must
still be open (`closed`). An arrival also needs the dispatch to have happened
in the same `$session` (`stale_session`). A new session never takes over an
older dispatch. `$arrivedAt` must lie from the dispatch up to the report
(`outside_window`). Dispatching again in the same session is `changed:
false`. Both methods do only this database work. The worker records the
dispatch, commits, and only then sends the command; nothing is sent under the
lock. A command that then fails to send leaves the occurrence `dispatched`
until its window ends and it is `missed`. The session is stored but never
part of a view, so no answer includes it.

**Late arrival is refused.** Because the NPC is swept at the report's
`$gamets`, a report at or after `ends_at` leaves the occurrence `missed` and
answers `closed`, even for an arrival observed inside the window. The last
game time that counts is `ends_at - 1`, reported then. The server cannot tell
a late report from a replayed or reordered one, and counting it could credit
a visit the game did not finish. A missed occurrence is never made up, so
refusing only loses that credit.

Loading an older save restores the closed outcomes from that retained save
and invalidates open dispatches. Each NPC keeps at most 48 closed occurrences
per playthrough. Older ones are deleted on its next claim.

## Editor API

Local editor routes under `/api/v1/edit/npc-schedules/{playthrough_id}/{character_id}`.
The owner is always in the path: a lowercase UUID and a character ID, with
no fallback to the active playthrough and no lookup by name. Schedule IDs,
revisions and `destination_location_id` are decimal text, so a browser
cannot round them.

| Method | Path | Body | Answer |
| --- | --- | --- | --- |
| GET | `…/{character_id}` | | 200 `{playthrough_id, character_id, items, max}` |
| POST | `…/{character_id}` | exactly the seven fields | 201 `{item, changed: true}` |
| GET | `…/{schedule_id}` | | 200 `{item}` |
| PUT | `…/{schedule_id}` | the seven fields, `expected_revision`, `rebind_key` (null or a key) | 200 `{item, changed}` |
| GET | `…/occurrences` | | 200 `{playthrough_id, character_id, items}`: the 50 newest reservations |

Checks run before any database work, in this order: `LocalAccess` (403
`forbidden`), the path (404), the method (405 with `Allow`), and for a write
`SameOriginRequest` with `X-Chevo-Request: npc-schedules` (403
`invalid_origin`). Then query options (none are accepted) and the body (a
flat JSON object of at most 4096 bytes) are checked (400). A value the DAO
refuses is 400. `not_found` is 404. Every other refusal is 409 with the
reason as `error`, plus `item`, `destination` or `conflict_schedule_id` when
the DAO returns them. Answers are `no-store`. A 500 logs only
`npc_schedule_edit_failed` with the exception class. No route claims, defers
or marks an arrival.

An occurrence is listed without its `token`. The token is only for commands
to the game and reports back, so no editor or user answer ever includes it.

## Explicit tick

`php bin/npc-schedule-tick.php <character-id> <schedule-id> <revision>`
advances one pending operation for the active load or starts the specified
due occurrence. For a manually started test near the activity start,
`--follow-seconds=1..300` polls briefly so Travel release and Stay can land
within the native observation window. There is no background registration.
The NPC must resolve to one placed actor. A curated or
player-marked place may be authored; execution requires a game location with
a marker the native plugin accepts.

The execution journal keeps the candidate and the phase across restarts.
The native clock supplies a fresh connection witness each tick. An uncertain
apply is reconciled using its original operation token. The tick tries another
candidate only after the plugin explicitly rejects that marker. Travel and Stay
use distinct tokens. The pending Travel release is saved before the release is
sent, and the Stay is applied at the activity start after Travel arrival.

Closed Stay credit requires the native `stayed` / `stay_complete` result in
the same load. A new load never resumes the old token. Closed outcomes
participate in save rollback; a restored outcome gives no native authority.

No automatic worker is registered. Actual marker arrival, Stay, direct orders,
and disconnect behavior still require authorized Skyrim acceptance. If the
server never comes back, the current plugin does not time out Travel on its
own.

## Retention

The authored schedule and live occurrence tables are separate from NPC history. Save marks have a playthrough foreign key and follow retained save limits.
A schedule whose NPC, playthrough or destination is gone stays readable by its
exact owner, and `checkUse()` refuses it.

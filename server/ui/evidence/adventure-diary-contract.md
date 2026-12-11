# Adventure event calendar versus authored Diaries

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`.
The active Roleplay hub embeds `ui/adventurelog.php` and `ui/diarylog.php`, not
their older addon pages. This audits those reachable workflows; it does not
accept every inline control or legacy addon.

## Adventure Log is an event read projection

The donor reads eventlog, curates 15 narrative event types, transforms text,
people and location/time strings and presents calendar/day views. It does not
require a separate authored Adventure Log entry store. Earlier ledger wording
that grouped its storage prerequisite with Diaries was incorrect.

| Adventure action | Required native read work |
| --- | --- |
| Gregorian/Tamrielic calendar; month/year/day selection | Bounded selected-playthrough counts and date ranges. Distinguish server audit UTC from game time; reuse native epoch/month rules rather than parsing donor location prose or treating game ticks as Unix seconds. |
| Day events and location grouping | Map the donor type/formatting policy to native typed observations, stable participant/location identities and available payload text. Generic raw event JSON alone is not acceptance of the narrated/grouped view. |
| Download Current Date / Entire Adventure Log | Complete bounded consistent export with explicit scope/clock/filter metadata, size refusal and stable ordering. A downloaded current page is not the entire log. |

Native context-event storage and WorldManager's clock already supply the basic
data/time foundation. Missing work is a calendar/date/export projection and
consumer-backed presentation mapping, not a new diary producer. Native game
time is GameDaysPassed times 10000000, starting on 17 Last Seed, 4E 201; its
months follow a 365-day year without leap days. Native date labels and current
catalog names do not prove historical names or donor text equivalence.

The next read-only implementation should establish bounded month counts and
day paging against those existing records before building the calendar and
export. It must not invent new narrative events, rewrite history, start a
worker or require diary authoring merely to browse observations.

## Diaries requires a different durable contract

The donor reads diarylog entries with topic/content/tags/people/location and
server/game clocks. Its people mode includes author counts and per-person
entries; calendar modes and CSV exports use the diary store. It supports entry
View/Edit, single Delete and typed-confirmation Delete All. These are distinct
from memory summaries, book-read observations and Adventure event rows.

The active `ui/diary_book.php` is also linked from the NPC editor and Diaries
page. It aggregates matching entries into printable HTML with Print / Save as
PDF. It is separate from the older addon's page-turning/browser-speech scripts.
Its name-substring author filter is not a stable native author/playthrough
contract. The follow-up source/probe audit is in
`donor-addon-script-contracts.md`; no native diary print or store is implied.

Audio is another operation: diarylog.php calls ui/api/chim_diary_audio.php for
an entry. The handler resolves its author/profile/TTS configuration and may
generate/cache speech before returning an audio URL or WAV. Play is not always
a passive existing-file read. Native Studio's short audition is not a durable
entry-bound diary/audio subsystem and a generated WAV is not heard acceptance.

No native diary entry store/producer/admin read or edit API was found in the
inspected source. A contract must settle exact author/playthrough identity,
entry generation and ownership, revisions, shared/derived data, guarded edits,
deletion/recovery, bounded calendar/person/export reads and audio provenance,
content-version/cache identity, cost, cancellation and unknown outcomes.

The user was asked whether Diaries should remain owner blockers or also receive
a separate subsystem plan. No answer is assumed and no owner message has been
sent. Adventure's read-only projection is separate from that decision. Preserve
timeline, memory, narrator and TTS ownership; no entry or audio is generated.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-adventure-diary-contract` in CHIM.
Three pure existing-clock checks verify epoch, month and year boundaries.
Nine GET-only root/nested checks confirm native observation storage and absent
Adventure/Diary edit entities/routes. No private content is retained.
Three additional root/nested page reads verify the corrected unavailable-page
text; the changed UI front controller passes PHP lint and diff checks. Donor
calendar, entry and audio handlers were source-inspected, not executed or
data-replayed. Calendar browsing/export, durable diary writes/audio, provider,
browser/game acceptance and independent review remain unverified.

The unavailable Adventure destination now describes the missing calendar/day/
download UI without falsely requiring authored log storage. No producer,
schema, worker, repository test/dependency, merge or production deployment.

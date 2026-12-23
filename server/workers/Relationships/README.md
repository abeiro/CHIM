# Directed gameplay relationships

Relationship checkpoints are immutable. Their opaque tokens are scoped to a
playthrough and identify the exact applied state regardless of game time.
The matched native client qualifies full output and echoes the accepted evidence
before the worker can evaluate it. Full output is `audio_completed` (the line's
audio played to its end) or `subtitle_completed` (the line had no audio, for
example without TTS, and its whole subtitle was shown); a reply is eligible with
or without TTS audio, except one split into inline narration parts, which still
needs its own audio. A later settled exchange applies the offer.
`relationships.update_chance` (default 100) admits only that percent of
acknowledged exchanges to the worker queue, chosen from a hash of the grant and
exchange IDs; the rest are acknowledged without evaluation. An NPC → player exchange
of an NPC with `relationships.sentiments.enabled` is also acknowledged without
evaluation: Sentiment Relationships learns that pair instead
([SentimentManager](../../managers/SentimentManager/README.md#old-relationships)).

Each checkpoint contains at most 128 outgoing pairs. It contains no dialogue,
names, notes or provider data. Loading starts a new grant and drops the old
grant's pending work and proof. Resolved state still respects current authored
baseline revisions and endpoint validity. Speech proof records the affinity and
type baseline revisions at settlement. An authored baseline change before the
native echo or worker claim makes that proof ineligible for evaluation. An
older proof without these revisions is also ineligible. A source NPC's outgoing
automatic-update lock is checked with that same claim and publication. While
it is on, that source is not sent to a model. A lock or unlock moves the lock
revision and invalidates older claims and offers that have yet to reach the
client. Already queued work can be evaluated after unlocking. The client can
still acknowledge an offer it has received. Pair locks stay on their rows.
An exposed offer is still applied after an authored baseline edit. The history
row staged for it is settled from the baselines current at that apply, or at
the save load that adopts the offer. Settlement does not change which offers
qualify, and it does not remove an automatic row that was already applied.

The database caps each serialized payload at 32 KiB. At that ceiling, 10,000
state-changing offers represent up to 312.5 MiB of payload before database
overhead, backups and write-ahead logs. Total storage grows with the number
of issued tokens. Save reachability is unknown, so even unacknowledged
offers are retained until explicit playthrough deletion. A no-change
disposition consumes the batch and its proof without issuing a checkpoint.
An invalid or unavailable token yields authored state and a diagnostic
reason at the restore boundary.

After registration and matched-client validation, a deployment may opt in
using [the cron example](../../examples/services/chim-relationships.cron).
It expects the existing OS cron daemon, chim service user, runtime paths
and PHP configuration. Install and verify it before enabling the feature.
The single unit command uses a lock and watchdog. The model adapter has a
shorter deadline so a worker can record an ordinary provider failure before
the watchdog stops it.

## Relationship Logs

A learned change records its directed pair, effective affinity and type
before and after, and its dialogue evaluation source when the worker issues
the checkpoint. The log stores no dialogue or author notes. The active
playthrough's applied checkpoint selects up to 50 changes for
`GET /api/v1/edit/relationship-logs`, newest first by checkpoint ancestry.
Loading an earlier save selects that save's history. If Never Clear
Relationship Data chooses a retained checkpoint, the log follows it.
Restores do not write change records. Older checkpoints can contribute to
current relationships even when their changes predate the log. Authored
relationship settings persist across loads and do not appear in this history.

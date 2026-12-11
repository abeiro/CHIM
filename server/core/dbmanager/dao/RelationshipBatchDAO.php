<?php

/** Manages a bounded queue of acknowledged relationship proof and one offer per load. */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Chevo\Core\Entities\Relationships\RelationshipPair;
use Chevo\Core\Entities\System\RelationshipCheckpointHistory;
use Doctrine\DBAL\Connection;

final readonly class RelationshipBatchDAO
{
    public const MAX_PENDING = 32;

    /** Uses the existing active-playthrough or worker-control transaction. */
    public function __construct(private Connection $connection)
    {
    }

    /** Locks the exact current load. Callers must already hold the appropriate timeline lock. */
    public function lockSession(string $playthrough): ?array
    {
        $row = $this->connection->fetchAssociative(
            'SELECT playthrough_id, session_id, grant_id, applied_token, offered_token, offered_exchange, offered_exposed '
            . 'FROM core_relationship_session WHERE playthrough_id = ? FOR UPDATE',
            [$playthrough]
        );

        return $row === false ? null : $row;
    }

    /** Recognizes an exact native apply echo, consumes the evidence staged with it and moves the retained pointer. */
    public function promote(array $session, ?string $token): ?array
    {
        if ($token === $session['applied_token']) {
            return $session;
        }
        if ($token === null || $token !== $session['offered_token'] || !(bool) $session['offered_exposed']) {
            return null;
        }
        // The session row is already locked. Settlement then locks each staged pair and rewrites that row
        // from the current baselines. It does not withdraw an exposed offer, and a repeat of this token does
        // not reach here once applied_token has moved.
        RelationshipCheckpointHistory::settle($this->connection, $session['playthrough_id'], $token);
        $this->dispose($session['grant_id'], $session['offered_exchange']);
        $this->connection->executeStatement(
            'UPDATE core_relationship_session SET applied_token = ?, offered_token = NULL, offered_exchange = NULL, offered_exposed = FALSE WHERE grant_id = ?',
            [$token, $session['grant_id']]
        );
        // The confirmed checkpoint becomes the playthrough's retained state, whether or not retention is on now.
        (new RelationshipSessionDAO($this->connection))->point($session['playthrough_id'], $token);
        $session['applied_token'] = $token;
        $session['offered_token'] = $session['offered_exchange'] = null;
        $session['offered_exposed'] = false;

        return $session;
    }

    /** Enqueues each completed proof once after the current native client echoes its acknowledgement. */
    public function admit(string $grant, string $exchange): bool
    {
        $this->connection->executeStatement(
            'INSERT INTO core_relationship_batch (grant_id, exchange_id) SELECT :grant, :exchange '
            . 'WHERE (SELECT COUNT(*) FROM core_relationship_batch WHERE grant_id = :grant) < :cap '
            . 'ON CONFLICT DO NOTHING',
            ['grant' => $grant, 'exchange' => $exchange, 'cap' => self::MAX_PENDING]
        );

        return $this->connection->fetchOne(
            'SELECT 1 FROM core_relationship_batch WHERE grant_id = ? AND exchange_id = ?', [$grant, $exchange]
        ) !== false;
    }

    /** Reads the original proof and its per-message text hashes without storing any dialogue. */
    public function proofs(string $grant, string $exchange): array
    {
        return $this->connection->fetchAllAssociative(
            'SELECT message_id, event_id, speaker_side, text_sha256, origin FROM core_relationship_output_proof '
            . 'WHERE grant_id = ? AND exchange_id = ? ORDER BY message_id',
            [$grant, $exchange]
        );
    }

    /** Locks endpoint creation/deletion and the active scope before taking the grant lock. */
    public function lockActive(string $playthrough): bool
    {
        return $this->connection->fetchOne(
            'SELECT 1 FROM core_playthrough WHERE playthrough_id = ? AND active FOR UPDATE', [$playthrough]
        ) !== false;
    }

    /** Checks pending work without taking a lease. */
    public function pending(): int
    {
        return (int) $this->connection->fetchOne(
            'SELECT COUNT(*) FROM core_relationship_batch b JOIN core_relationship_session s USING (grant_id) '
            . 'JOIN core_playthrough p USING (playthrough_id) WHERE p.active AND s.offered_token IS NULL '
            . 'AND b.ready_at <= clock_timestamp() AND (b.claim_until IS NULL OR b.claim_until <= clock_timestamp()) '
            . 'AND NOT EXISTS (SELECT 1 FROM core_relationship_output_proof proof '
            . 'JOIN core_relationship_source_lock source_lock ON source_lock.playthrough_id = s.playthrough_id '
            . "AND proof.origin->'source_character_id' = to_jsonb(source_lock.source_character_id) "
            . 'WHERE proof.grant_id = b.grant_id AND proof.exchange_id = b.exchange_id AND source_lock.locked)'
        );
    }

    /**
     * Locks the next ready batch without charging an attempt.
     *
     * The caller decides eligibility, including the source automatic-update lock,
     * before charge(). A locked source can therefore be left queued and is not
     * sent to a model. An existing live lease still blocks a second claim.
     *
     * $except lists exchanges already seen in this transaction, so a locked source
     * does not hide a later batch from another source.
     *
     * @param list<string> $except
     * @return array{exchange_id: string, attempts: int}|null
     */
    public function lockReady(string $grant, array $except = []): ?array
    {
        if ($this->connection->fetchOne(
            'SELECT 1 FROM core_relationship_batch WHERE grant_id = ? AND claim_until > clock_timestamp() LIMIT 1',
            [$grant]
        ) !== false) {
            return null;
        }
        $sql = 'SELECT exchange_id, attempts FROM core_relationship_batch WHERE grant_id = ? '
            . 'AND ready_at <= clock_timestamp() AND (claim_until IS NULL OR claim_until <= clock_timestamp()) ';
        $parameters = [$grant];
        if ($except !== []) {
            $sql .= 'AND exchange_id NOT IN (' . implode(', ', array_fill(0, count($except), '?')) . ') ';
            array_push($parameters, ...$except);
        }
        $sql .= 'ORDER BY admitted_at, exchange_id LIMIT 1 FOR UPDATE';
        $batch = $this->connection->fetchAssociative($sql, $parameters);

        return $batch === false ? null : ['exchange_id' => (string) $batch['exchange_id'], 'attempts' => (int) $batch['attempts']];
    }

    /**
     * Charges one attempt and leases the batch already locked by lockReady().
     *
     * @return array{exchange_id: string, claim_id: string}|null
     */
    public function charge(string $grant, string $exchange): ?array
    {
        $claimId = $this->connection->fetchOne(
            "UPDATE core_relationship_batch SET attempts = attempts + 1, claim_id = gen_random_uuid(), "
            . "claim_until = clock_timestamp() + interval '65 seconds' "
            . 'WHERE grant_id = ? AND exchange_id = ? AND attempts < 3 RETURNING claim_id',
            [$grant, $exchange]
        );

        return is_string($claimId) ? ['exchange_id' => $exchange, 'claim_id' => $claimId] : null;
    }

    /** Refuses work after lease expiry, reassignment or disposal. */
    public function owns(string $grant, string $exchange, string $claim): bool
    {
        return $this->connection->fetchOne(
            'SELECT 1 FROM core_relationship_batch WHERE grant_id = ? AND exchange_id = ? AND claim_id = ? '
            . 'AND claim_until > clock_timestamp() FOR UPDATE',
            [$grant, $exchange, $claim]
        ) !== false;
    }

    /** Releases this lease and waits for a future bounded attempt. */
    public function retry(string $grant, string $exchange): void
    {
        $this->connection->executeStatement(
            "UPDATE core_relationship_batch SET claim_id = NULL, claim_until = NULL, "
            . "ready_at = clock_timestamp() + interval '30 seconds' WHERE grant_id = ? AND exchange_id = ?",
            [$grant, $exchange]
        );
    }

    /**
     * Holds one persisted child until the native client echoes its application.
     *
     * $sourceLockRevision is the outgoing automatic-update lock revision captured
     * with the offer. A later lock or unlock makes that offer stale.
     */
    public function offer(string $grant, string $exchange, string $token, int $authorRevision, int $sourceLockRevision): void
    {
        $this->connection->executeStatement(
            'UPDATE core_relationship_batch SET offered_author_revision = ?, offered_source_lock_revision = ? '
            . 'WHERE grant_id = ? AND exchange_id = ?',
            [$authorRevision, $sourceLockRevision, $grant, $exchange]
        );
        $this->connection->executeStatement(
            'UPDATE core_relationship_session SET offered_token = ?, offered_exchange = ?, offered_exposed = FALSE WHERE grant_id = ?',
            [$token, $exchange, $grant]
        );
    }

    /**
     * Offers a checkpoint that no dialogue exchange produced, such as a plugin's change toward the player.
     *
     * The caller holds the session lock and has checked that no offer is waiting. It is sent and applied
     * like any offer; with no exchange there is no batch row to update or dispose.
     */
    public function offerWithoutExchange(string $grant, string $token): void
    {
        $this->connection->executeStatement(
            'UPDATE core_relationship_session SET offered_token = ?, offered_exchange = NULL, offered_exposed = FALSE WHERE grant_id = ?',
            [$token, $grant]
        );
    }

    /** Makes the first exposure irreversible in the same transaction as queue completion. */
    public function expose(string $grant, string $token): void
    {
        $this->connection->executeStatement(
            'WITH exposed AS (UPDATE core_relationship_session SET offered_exposed = TRUE '
            . 'WHERE grant_id = ? AND offered_token = ? RETURNING playthrough_id, offered_token) '
            . 'UPDATE core_relationship_checkpoint c SET history_exposed = TRUE FROM exposed e '
            . 'WHERE c.playthrough_id = e.playthrough_id AND c.token = e.offered_token AND NOT c.history_exposed',
            [$grant, $token]
        );
    }

    /** Reads the captured author revision while the current grant is locked. */
    public function offeredRevision(string $grant, string $exchange): ?int
    {
        $value = $this->connection->fetchOne(
            'SELECT offered_author_revision FROM core_relationship_batch WHERE grant_id = ? AND exchange_id = ?',
            [$grant, $exchange]
        );

        return $value === false || $value === null ? null : (int) $value;
    }

    /**
     * Reads the source-lock revision stored with an offer, or null when that offer predates the witness.
     */
    public function offeredSourceLockRevision(string $grant, string $exchange): ?int
    {
        $value = $this->connection->fetchOne(
            'SELECT offered_source_lock_revision FROM core_relationship_batch WHERE grant_id = ? AND exchange_id = ?',
            [$grant, $exchange]
        );

        return $value === false || $value === null ? null : (int) $value;
    }

    /** Retires an offer no longer eligible to be sent. The issued token remains durable. */
    public function withdrawOffer(array $session): array
    {
        $this->dispose($session['grant_id'], $session['offered_exchange']);
        $this->connection->executeStatement(
            'UPDATE core_relationship_session SET offered_token = NULL, offered_exchange = NULL, offered_exposed = FALSE WHERE grant_id = ?',
            [$session['grant_id']]
        );
        $session['offered_token'] = $session['offered_exchange'] = null;
        $session['offered_exposed'] = false;

        return $session;
    }

    /**
     * Reads the outgoing automatic-update lock after the pair's NPC endpoints and before any pair row.
     *
     * Call it before baseline() on a path that also locks the pair. The order is
     * then endpoint, the outgoing advisory lock, this lock row, then the pair.
     * Callers that already hold the timeline and session locks must keep that
     * order ahead of this method. Absence is unlocked at revision 0. A missing
     * endpoint locks nothing further and returns null.
     *
     * @return array{locked: bool, revision: int}|null
     */
    public function sourceAutomaticLock(string $playthrough, RelationshipPair $pair): ?array
    {
        if (!$this->lockEndpoints($pair)) {
            return null;
        }
        RelationshipConfigDAO::serializeOutgoing($playthrough, $pair->source);
        $row = $this->connection->fetchAssociative(
            'SELECT locked, revision FROM core_relationship_source_lock '
            . 'WHERE playthrough_id = ? AND source_character_id = ? FOR SHARE',
            [$playthrough, $pair->source]
        );
        if ($row === false) {
            return ['locked' => false, 'revision' => 0];
        }

        return ['locked' => self::storedBoolean($row['locked']), 'revision' => (int) $row['revision']];
    }

    /**
     * Reads only public baseline state and locks the exact live endpoints and author row.
     *
     * A caller that also needs sourceAutomaticLock() must take that lock first,
     * so the outgoing advisory lock is held before this pair row.
     */
    public function baseline(string $playthrough, RelationshipPair $pair): ?array
    {
        if (!$this->lockEndpoints($pair)) {
            return null;
        }
        $row = $pair->targetId === null ? false : $this->connection->fetchAssociative(
            'SELECT baseline_affinity, baseline_type, affinity_baseline_revision, type_baseline_revision, revision, '
            . 'automatic_updates_locked, removed_at_revision '
            . 'FROM core_relationship_config WHERE playthrough_id = ? AND source_character_id = ? AND target_character_id = ? FOR SHARE',
            [$playthrough, $pair->source, $pair->targetId]
        );
        if ($row === false) {
            return ['affinity' => 0, 'type' => 'neutral', 'affinity_revision' => 0, 'type_revision' => 0, 'revision' => 0, 'locked' => false];
        }

        // A tombstone keeps its moved markers and is locked to the runtime, so an older override cannot start again.
        $removed = $row['removed_at_revision'] !== null;

        return [
            'affinity' => (int) $row['baseline_affinity'], 'type' => $row['baseline_type'],
            'affinity_revision' => (int) $row['affinity_baseline_revision'], 'type_revision' => (int) $row['type_baseline_revision'],
            'revision' => (int) $row['revision'], 'locked' => $removed || (bool) $row['automatic_updates_locked'],
        ];
    }


    /** Matches the public baseline markers recorded on the original speech proof. */
    public function matchesProofBaseline(?array $baseline, ?array $evidence): bool
    {
        return $baseline !== null && $evidence !== null && !$baseline['locked']
            && $baseline['affinity_revision'] === $evidence['affinity_baseline_revision']
            && $baseline['type_revision'] === $evidence['type_baseline_revision'];
    }

    /**
     * Locks the source NPC, and the target NPC when there is one, in ascending ID order.
     *
     * A missing character stops before later locks. The same transaction may lock
     * these rows again; PostgreSQL keeps the stronger lock.
     */
    private function lockEndpoints(RelationshipPair $pair): bool
    {
        $endpoints = [$pair->source];
        if ($pair->targetId !== null) {
            $endpoints[] = $pair->targetId;
        }
        sort($endpoints);
        foreach ($endpoints as $id) {
            if ($this->connection->fetchOne('SELECT 1 FROM core_npc WHERE character_id = ? FOR KEY SHARE', [$id]) === false) {
                return false;
            }
        }

        return true;
    }

    /** Reads a PostgreSQL boolean without treating the text "f" as true. */
    private static function storedBoolean(mixed $value): bool
    {
        return $value === true || $value === 1 || $value === '1' || $value === 't' || $value === 'true';
    }

    /** Removes work that cannot become eligible again after first settlement. An offer without an exchange has none. */
    public function dispose(string $grant, ?string $exchange): void
    {
        if ($exchange === null) {
            return;
        }
        $this->connection->executeStatement('DELETE FROM core_relationship_batch WHERE grant_id = ? AND exchange_id = ?', [$grant, $exchange]);
        $this->connection->executeStatement('DELETE FROM core_relationship_output_proof WHERE grant_id = ? AND exchange_id = ?', [$grant, $exchange]);
    }
}

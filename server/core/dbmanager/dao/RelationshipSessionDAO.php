<?php

/** Replaces the current relationship grant and records exact, session-local output proofs. */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Chevo\Core\Entities\Relationships\RelationshipLoadRequest;
use Chevo\Core\Entities\System\RelationshipCheckpointHistory;
use Doctrine\DBAL\Connection;

final readonly class RelationshipSessionDAO
{
    private const MAX_PROOFS = 256;

    /** Uses the caller's load or dialogue transaction. */
    public function __construct(private Connection $connection)
    {
    }

    /**
     * Runs inside the existing load transaction after normal NPC restoration.
     *
     * The loaded save's token is answered unchanged. With relationships.never_clear_data on and a client
     * that sent relationship_retention, the playthrough's retained checkpoint may be applied instead; it
     * is then answered as retained_token beside the saved token. A repeated session gets its first answer.
     */
    public function load(string $playthrough, ?string $session, ?RelationshipLoadRequest $request, bool $neverClear = false): ?array
    {
        $current = $this->connection->fetchAssociative('SELECT * FROM core_relationship_session FOR UPDATE');
        if ($request === null || $session === null || $request->state === 'invalid') {
            $this->revoke();

            return $request === null ? null : ['version' => 1, 'reason' => 'unqualified_checkpoint'];
        }

        $checkpoints = new RelationshipCheckpointDAO($this->connection);
        $token = $request->token;
        if ($token !== null && $checkpoints->read($playthrough, $token) === null) {
            $this->revoke();

            return ['version' => 1, 'reason' => 'checkpoint_unavailable'];
        }
        if ($current !== false && $current['playthrough_id'] === $playthrough && $current['session_id'] === $session) {
            // A retry must repeat the first request exactly; it gets the first answer and never touches newer state.
            if ($current['loaded_token'] !== $token || (bool) $current['retention_requested'] !== $request->retention) {
                $this->revoke();

                return ['version' => 1, 'reason' => 'session_checkpoint_mismatch'];
            }

            return $this->grantAnswer($playthrough, $session, $token, $current['grant_id'], $current['retained_token']);
        }

        // With the setting on, a client without the marker gets the saved token and leaves the pointer alone.
        $retained = null;
        if ($neverClear && $request->retention) {
            $retained = $this->retainedFor($playthrough, $token, $current === false ? null : $current, $checkpoints);
        } elseif (!$neverClear) {
            // A normal load moves the pointer to the loaded save, including back to no checkpoint.
            $this->point($playthrough, $token);
        }
        // An exposed checkpoint can be saved before its client echo. Its durable
        // exposure still qualifies history settlement after a different load revokes the old session.
        $applied = $retained ?? $token;
        if ($applied !== null) {
            RelationshipCheckpointHistory::settle($this->connection, $playthrough, $applied);
        }
        $this->revoke();
        $grant = $this->connection->fetchOne(
            'INSERT INTO core_relationship_session '
            . '(playthrough_id, session_id, grant_id, loaded_token, applied_token, retention_requested, retained_token) '
            . 'VALUES (:playthrough, :session, gen_random_uuid(), :token, :applied, :retention, :retained) RETURNING grant_id',
            [
                'playthrough' => $playthrough, 'session' => $session, 'token' => $token, 'applied' => $applied,
                'retention' => $request->retention ? 'true' : 'false', 'retained' => $retained,
            ]
        );

        return $this->grantAnswer($playthrough, $session, $token, $grant, $retained);
    }

    /**
     * Picks the checkpoint an opted-in, matched load applies, keeping the pointer current; null keeps the saved token.
     *
     * Only the playthrough's own valid pointer can replace the saved token. One exception keeps a save made
     * after talking: when the saved token is the exposed offer of the current grant of this playthrough and
     * that offer's parent is still the pointer, the newer saved token becomes the pointer. Nothing else is
     * guessed: no other offer, timestamp, playthrough or unavailable checkpoint is ever chosen.
     */
    private function retainedFor(string $playthrough, ?string $token, ?array $current, RelationshipCheckpointDAO $checkpoints): ?string
    {
        $pointer = $this->connection->fetchOne(
            'SELECT relationship_retained_token FROM core_playthrough WHERE playthrough_id = ?', [$playthrough]
        );
        $pointer = is_string($pointer) && $checkpoints->read($playthrough, $pointer) !== null ? $pointer : null;
        if ($pointer === null) {
            // Nothing is retained yet: this load starts the retained state from the save.
            $this->point($playthrough, $token);

            return null;
        }
        if ($token !== null && $current !== null && $current['playthrough_id'] === $playthrough
            && $current['offered_token'] === $token && (bool) $current['offered_exposed'] && $current['applied_token'] === $pointer
        ) {
            $this->point($playthrough, $token);

            return null;
        }

        return $pointer === $token ? null : $pointer;
    }

    /** Moves the playthrough's retained checkpoint pointer; the caller holds the load or dialogue lock of that row. */
    public function point(string $playthrough, ?string $token): void
    {
        $this->connection->executeStatement(
            'UPDATE core_playthrough SET relationship_retained_token = ? WHERE playthrough_id = ? '
            . 'AND relationship_retained_token IS DISTINCT FROM ?',
            [$token, $playthrough, $token]
        );
    }

    /** Builds the guarded load answer; retained_token is present only when a distinct checkpoint is applied. */
    private function grantAnswer(string $playthrough, string $session, ?string $token, string $grant, ?string $retained): array
    {
        $answer = ['version' => 1, 'playthrough_id' => $playthrough, 'session_id' => $session, 'token' => $token, 'grant' => $grant];
        if ($retained !== null) {
            $answer['retained_token'] = $retained;
        }

        return $answer;
    }

    /** Removes current qualification and its transient work, leaving checkpoints intact. */
    public function revoke(): void
    {
        if ($this->connection->fetchOne("SELECT to_regclass('core_relationship_session') IS NOT NULL")) {
            $this->connection->executeStatement('DELETE FROM core_relationship_session');
        }
    }

    /** Checks the full grant while holding its row until the current dialogue transaction completes. */
    public function matches(string $playthrough, string $session, string $grant): bool
    {
        return $this->connection->fetchOne(
            'SELECT 1 FROM core_relationship_session '
            . 'WHERE playthrough_id = :playthrough AND session_id = :session AND grant_id = :grant FOR UPDATE',
            ['playthrough' => $playthrough, 'session' => $session, 'grant' => $grant]
        ) !== false;
    }

    /**
     * Adds one first-settled proof or reads the existing proof for an exact retry.
     * The caller already holds the grant lock. No raw dialogue enters the proof table.
     */
    public function recordProof(
        string $grant,
        string $exchange,
        int $message,
        int $event,
        string $side,
        string $textHash,
        array $origin,
        bool $firstSettlement
    ): array {
        $args = [
            'grant' => $grant, 'exchange' => $exchange, 'message' => $message, 'event' => $event,
            'side' => $side, 'hash' => $textHash, 'origin' => json_encode($origin, JSON_THROW_ON_ERROR),
        ];
        if ($firstSettlement) {
            $this->connection->executeStatement(
                "DELETE FROM core_relationship_output_proof p WHERE p.grant_id = ? "
                . "AND p.created_at < clock_timestamp() - interval '10 minutes' AND NOT EXISTS ("
                . "SELECT 1 FROM core_relationship_batch b WHERE b.grant_id = p.grant_id AND b.exchange_id = p.exchange_id)",
                [$grant]
            );
            $args['cap'] = self::MAX_PROOFS;
            $this->connection->executeStatement(
                'INSERT INTO core_relationship_output_proof (grant_id, exchange_id, message_id, event_id, speaker_side, text_sha256, origin) '
                . 'SELECT :grant, :exchange, :message, :event, :side, :hash, CAST(:origin AS JSONB) '
                . 'WHERE (SELECT COUNT(*) FROM core_relationship_output_proof WHERE grant_id = :grant) < :cap '
                . 'ON CONFLICT (grant_id, message_id) DO NOTHING',
                $args
            );
            unset($args['cap']);
        }
        $exact = $this->connection->fetchOne(
            'SELECT 1 FROM core_relationship_output_proof WHERE grant_id = :grant AND exchange_id = :exchange '
            . 'AND message_id = :message AND event_id = :event AND speaker_side = :side AND text_sha256 = :hash AND origin = CAST(:origin AS JSONB)',
            $args
        );
        if ($exact === false) {
            return [];
        }

        return $this->connection->fetchAllAssociative(
            'SELECT message_id, event_id, speaker_side, text_sha256 FROM core_relationship_output_proof '
            . 'WHERE grant_id = :grant AND exchange_id = :exchange AND origin = CAST(:origin AS JSONB)',
            ['grant' => $grant, 'exchange' => $exchange, 'origin' => $args['origin']]
        );
    }
}

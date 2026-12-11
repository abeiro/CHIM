<?php

/** Reads and writes the last admitted combat bark of one playthrough, and finds a bark's request, inside the caller's transaction. */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Chevo\Core\DbManager\Types\PreciseDateTimeType;
use DateTimeImmutable;
use Doctrine\DBAL\Connection;

final class CombatBarkDAO
{
    public function __construct(private readonly Connection $db, private readonly string $playthrough)
    {
    }

    /**
     * Returns the time of the last admitted bark, or null when none was ever admitted in this playthrough.
     *
     * The caller holds the active playthrough row lock, so no other admission can change the row until it commits.
     */
    public function lastAdmitted(): ?DateTimeImmutable
    {
        $value = $this->db->fetchOne('SELECT admitted_at FROM core_combat_bark WHERE playthrough_id = ?', [$this->playthrough]);

        return $value === false ? null : $this->db->convertToPHPValue($value, PreciseDateTimeType::NAME);
    }

    /**
     * Stores $moment as the last admitted bark, creating the playthrough's single row the first time.
     */
    public function recordAdmitted(DateTimeImmutable $moment): void
    {
        $this->db->executeStatement(
            'INSERT INTO core_combat_bark (playthrough_id, admitted_at) VALUES (?, ?) '
            . 'ON CONFLICT (playthrough_id) DO UPDATE SET admitted_at = EXCLUDED.admitted_at',
            [$this->playthrough, $moment],
            [1 => PreciseDateTimeType::NAME]
        );
    }

    /**
     * Returns the request ID of the bark decided for this exact chain, playthrough and session, or null when there is none.
     *
     * Read through the chain index, so a replayed request is found even when it was skipped.
     */
    public function requestId(string $chain, string $session): ?string
    {
        $id = $this->db->fetchOne(
            "SELECT request_id FROM core_dialogue_request WHERE chain_id = ? AND request_type = 'dialogue.combat_bark' "
            . "AND request_payload->>'playthrough_id' = ? AND request_payload->>'session_id' = ? ORDER BY created_at LIMIT 1",
            [$chain, $this->playthrough, $session]
        );

        return is_string($id) ? $id : null;
    }

    /**
     * Tells whether a bark of this playthrough and session still has queued, generating or unfetched work.
     *
     * Same liveness as QueuedMessage::hasLiveInScopes, joined to the exact bark request so another load's bark never counts.
     */
    public function hasLive(string $session, DateTimeImmutable $now): bool
    {
        return $this->db->fetchOne(
            "SELECT 1 FROM core_message_queue m JOIN core_dialogue_request r ON r.request_id = m.request_id "
            . "WHERE m.request_scope = 'combat_bark' AND r.request_type = 'dialogue.combat_bark' "
            . "AND r.request_payload->>'playthrough_id' = ? AND r.request_payload->>'session_id' = ? "
            . "AND m.status IN ('pending', 'completed') AND (m.expires_at IS NULL OR m.expires_at > ?) LIMIT 1",
            [$this->playthrough, $session, $now],
            [2 => PreciseDateTimeType::NAME]
        ) !== false;
    }
}

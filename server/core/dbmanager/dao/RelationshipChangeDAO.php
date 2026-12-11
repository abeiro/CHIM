<?php

/**
 * Writes and reads committed visible relationship changes.
 *
 * A row is an add, a removal, or a change of visible affinity or type. It does
 * not store private notes, authored detail, custom guidance or dialogue.
 * An automatic row is written with its checkpoint and is read only when that
 * checkpoint is still on the applied lineage.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Chevo\Core\Entities\Relationships\RelationshipProposal;
use DateTimeImmutable;
use DateTimeInterface;
use DateTimeZone;
use Doctrine\DBAL\ArrayParameterType;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;
use InvalidArgumentException;

final class RelationshipChangeDAO
{
    public const RECENT_LIMIT = 10;

    private const TYPE_PATTERN = '/\A[a-z][a-z0-9_-]{0,49}\z/';

    /**
     * Uses the caller's connection so the row commits or rolls back with the change that caused it.
     */
    public function __construct(private readonly Connection $connection)
    {
    }

    /**
     * Inserts one visible delta. $reason is stored only when the caller already has a short public reason.
     *
     * $targetCharacterId is null when the target is the playthrough's player. $checkpointToken is set only
     * for the candidate checkpoint staged in the same transaction. One such checkpoint has one row per target.
     * Those values are provisional until the checkpoint is first applied; settlement may replace the row.
     * $significance is stored only together with a public reason, and the history read does not return it.
     */
    public function record(
        string $playthroughId,
        int $sourceCharacterId,
        ?int $targetCharacterId,
        string $kind,
        ?int $beforeAffinity,
        ?int $afterAffinity,
        ?string $beforeType,
        ?string $afterType,
        ?string $reason,
        ?int $gameTime,
        ?string $checkpointToken,
        bool $settled = false,
        ?int $significance = null,
    ): void {
        $this->check(
            $sourceCharacterId,
            $targetCharacterId,
            $kind,
            $beforeAffinity,
            $afterAffinity,
            $beforeType,
            $afterType,
            $reason,
            $gameTime,
            $significance
        );
        $createdAt = (new DateTimeImmutable('now', new DateTimeZone('UTC')))->format('Y-m-d H:i:s');
        $this->connection->executeStatement(
            'INSERT INTO core_relationship_change (playthrough_id, source_character_id, target_character_id, kind, '
            . 'before_affinity, after_affinity, before_type, after_type, reason, game_time, checkpoint_token, created_at, settled, significance) '
            . 'VALUES (:playthrough, :source, :target, :kind, :before_affinity, :after_affinity, :before_type, :after_type, '
            . ':reason, :game_time, :checkpoint_token, :created_at, :settled, :significance)',
            [
                'playthrough' => $playthroughId,
                'source' => $sourceCharacterId,
                'target' => $targetCharacterId,
                'kind' => $kind,
                'before_affinity' => $beforeAffinity,
                'after_affinity' => $afterAffinity,
                'before_type' => $beforeType,
                'after_type' => $afterType,
                'reason' => $reason,
                'game_time' => $gameTime,
                'checkpoint_token' => $checkpointToken,
                'created_at' => $createdAt,
                'settled' => $checkpointToken === null || $settled,
                'significance' => $significance,
            ],
            [
                'source' => ParameterType::INTEGER,
                'target' => $targetCharacterId === null ? ParameterType::NULL : ParameterType::INTEGER,
                'before_affinity' => $beforeAffinity === null ? ParameterType::NULL : ParameterType::INTEGER,
                'after_affinity' => $afterAffinity === null ? ParameterType::NULL : ParameterType::INTEGER,
                'game_time' => $gameTime === null ? ParameterType::NULL : ParameterType::INTEGER,
                'settled' => ParameterType::BOOLEAN,
                'significance' => $significance === null ? ParameterType::NULL : ParameterType::INTEGER,
            ]
        );
    }

    /**
     * Returns the newest committed changes for this exact playthrough and source, at most RECENT_LIMIT.
     *
     * Authored rows have no checkpoint and stay visible. An automatic row is visible when its checkpoint
     * is the applied checkpoint or one of that checkpoint's recorded parents.
     * A later authored edit does not remove or rewrite an automatic row that is already visible.
     * The applied checkpoint is the current session's applied token. With no session for this playthrough,
     * it is the retained pointer. A pending offer or a branch that pointer does not reach is omitted.
     * The caller has already checked that both exist. Names come from core_npc. A missing NPC stays
     * as "NPC #{id}". A player target has no character id and is named Player. Private text is not selected.
     *
     * @return list<array{
     *     id: int,
     *     kind: string,
     *     target_character_id: int|null,
     *     target_name: string,
     *     before_affinity: int|null,
     *     after_affinity: int|null,
     *     before_type: string|null,
     *     after_type: string|null,
     *     reason: string|null,
     *     game_time: int|null,
     *     created_at: string
     * }>
     */
    public function listRecent(string $playthroughId, int $sourceCharacterId): array
    {
        $parameters = ['playthrough' => $playthroughId, 'source' => $sourceCharacterId];
        $types = ['source' => ParameterType::INTEGER];
        $limit = self::RECENT_LIMIT;
        $columns = 'c.id, c.kind, c.target_character_id, c.before_affinity, c.after_affinity, c.before_type, '
            . 'c.after_type, c.reason, c.game_time, c.created_at';
        // Select the applied pointer and its history in one snapshot. A concurrent load
        // cannot move the pointer between choosing a branch and reading its changes.
        $sql = 'WITH RECURSIVE root AS ('
                . 'SELECT CASE WHEN s.playthrough_id IS NOT NULL THEN s.applied_token ELSE p.relationship_retained_token END AS token '
                . 'FROM core_playthrough p LEFT JOIN core_relationship_session s ON s.playthrough_id = p.playthrough_id '
                . 'WHERE p.playthrough_id = :playthrough'
                . '), lineage AS ('
                . 'SELECT ck.token, ck.parent_token FROM core_relationship_checkpoint ck JOIN root ON root.token = ck.token '
                . 'WHERE ck.playthrough_id = :playthrough AND ck.version = 1 '
                // Duplicate elimination also terminates a malformed cyclic chain.
                . 'UNION '
                . 'SELECT parent.token, parent.parent_token FROM lineage '
                . 'JOIN core_relationship_checkpoint parent ON parent.token = lineage.parent_token '
                . 'AND parent.playthrough_id = :playthrough AND parent.version = 1'
                . ') SELECT visible.id, visible.kind, visible.target_character_id, t.canonical_name AS target_name, '
                . 'visible.before_affinity, visible.after_affinity, visible.before_type, visible.after_type, '
                . 'visible.reason, visible.game_time, visible.created_at FROM ('
                . "(SELECT {$columns} FROM core_relationship_change c "
                . 'WHERE c.playthrough_id = :playthrough AND c.source_character_id = :source AND c.checkpoint_token IS NULL '
                . "ORDER BY c.id DESC LIMIT {$limit}) "
                . 'UNION ALL '
                . "(SELECT {$columns} FROM core_relationship_change c "
                . 'JOIN lineage ON lineage.token = c.checkpoint_token '
                . 'WHERE c.playthrough_id = :playthrough AND c.source_character_id = :source AND c.settled '
                . "ORDER BY c.id DESC LIMIT {$limit})"
                . ') visible LEFT JOIN core_npc t ON t.character_id = visible.target_character_id '
                . "ORDER BY visible.id DESC LIMIT {$limit}";
        $rows = $this->connection->fetchAllAssociative($sql, $parameters, $types);
        $items = [];
        foreach ($rows as $row) {
            $targetId = $row['target_character_id'] === null ? null : self::nullableInt($row['target_character_id']);
            $items[] = [
                'id' => (int) $row['id'],
                'kind' => (string) $row['kind'],
                'target_character_id' => $targetId,
                'target_name' => self::targetName($targetId, $row['target_name']),
                'before_affinity' => self::nullableInt($row['before_affinity']),
                'after_affinity' => self::nullableInt($row['after_affinity']),
                'before_type' => $row['before_type'] === null ? null : (string) $row['before_type'],
                'after_type' => $row['after_type'] === null ? null : (string) $row['after_type'],
                'reason' => $row['reason'] === null ? null : (string) $row['reason'],
                'game_time' => self::nullableInt($row['game_time']),
                'created_at' => self::createdAt($row['created_at']),
            ];
        }

        return $items;
    }

    /**
     * Returns the rows staged for one checkpoint, in the order their pair locks must be taken.
     *
     * @return list<array{source_character_id: int|string, target_character_id: int|string|null, reason: string|null, game_time: int|string|null, significance: int|string|null}>
     */
    public function staged(string $playthroughId, string $checkpointToken): array
    {
        return $this->connection->fetchAllAssociative(
            'SELECT h.source_character_id, h.target_character_id, h.reason, h.game_time, h.significance FROM core_relationship_change h '
            . 'JOIN core_relationship_checkpoint c ON c.playthrough_id = h.playthrough_id AND c.token = h.checkpoint_token '
            . 'WHERE h.playthrough_id = ? AND h.checkpoint_token = ? AND NOT h.settled AND c.history_exposed '
            . 'ORDER BY h.source_character_id, h.target_character_id NULLS FIRST',
            [$playthroughId, $checkpointToken]
        );
    }

    /**
     * Replaces one staged row at the apply that first makes it visible, or removes it when nothing still differs.
     *
     * The new row keeps the staged reason, significance and game time. Its id and created_at belong to this apply,
     * so it sorts after authored edits that committed while the offer was only staged. A second
     * settlement of the same row leaves it unchanged.
     *
     * @param array{kind: string, before_affinity: int, after_affinity: int, before_type: string, after_type: string}|null $change
     */
    public function replaceStaged(
        string $playthroughId,
        string $checkpointToken,
        int $sourceCharacterId,
        ?int $targetCharacterId,
        ?array $change,
        ?string $reason,
        ?int $gameTime,
        ?int $significance = null,
    ): void {
        $removed = $this->connection->executeStatement(
            'DELETE FROM core_relationship_change WHERE playthrough_id = :playthrough AND checkpoint_token = :token '
            . 'AND source_character_id = :source AND target_character_id IS NOT DISTINCT FROM :target AND NOT settled',
            [
                'playthrough' => $playthroughId,
                'token' => $checkpointToken,
                'source' => $sourceCharacterId,
                'target' => $targetCharacterId,
            ],
            [
                'source' => ParameterType::INTEGER,
                'target' => $targetCharacterId === null ? ParameterType::NULL : ParameterType::INTEGER,
            ]
        );
        if ($change === null || $removed !== 1) {
            return;
        }
        $this->record(
            $playthroughId,
            $sourceCharacterId,
            $targetCharacterId,
            $change['kind'],
            $change['before_affinity'],
            $change['after_affinity'],
            $change['before_type'],
            $change['after_type'],
            $reason,
            $gameTime,
            $checkpointToken,
            true,
            $significance
        );
    }

    /**
     * Folds settled public sentences for these directed pairs on the applied lineage.
     *
     * An unsettled or off-branch checkpoint contributes nothing. An authored removal of that
     * pair starts the fold again, so an older branch does not keep sentences cleared by that
     * removal, and a removal is not itself save-scoped. The history list is not changed.
     * Dialogue text is not selected.
     *
     * @param list<int> $targetCharacterIds
     * @return array<int, array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}>
     */
    public function automaticSignals(string $playthroughId, int $sourceCharacterId, array $targetCharacterIds): array
    {
        if ($targetCharacterIds === [] || $sourceCharacterId < 1) {
            return [];
        }
        $rows = $this->connection->fetchAllAssociative(
            'WITH RECURSIVE root AS ('
            . 'SELECT CASE WHEN s.playthrough_id IS NOT NULL THEN s.applied_token ELSE p.relationship_retained_token END AS token '
            . 'FROM core_playthrough p LEFT JOIN core_relationship_session s ON s.playthrough_id = p.playthrough_id '
            . 'WHERE p.playthrough_id = :playthrough'
            . '), lineage AS ('
            . 'SELECT ck.token, ck.parent_token FROM core_relationship_checkpoint ck JOIN root ON root.token = ck.token '
            . 'WHERE ck.playthrough_id = :playthrough AND ck.version = 1 '
            . 'UNION '
            . 'SELECT parent.token, parent.parent_token FROM lineage '
            . 'JOIN core_relationship_checkpoint parent ON parent.token = lineage.parent_token '
            . 'AND parent.playthrough_id = :playthrough AND parent.version = 1'
            . ') SELECT h.target_character_id, h.kind, h.reason, h.significance, h.checkpoint_token '
            . 'FROM core_relationship_change h '
            . 'WHERE h.playthrough_id = :playthrough AND h.source_character_id = :source AND h.settled '
            . 'AND h.target_character_id IN (:targets) AND ('
            . "(h.checkpoint_token IS NULL AND h.kind = 'remove') "
            . 'OR (h.reason IS NOT NULL AND h.significance IS NOT NULL '
            . 'AND h.checkpoint_token IN (SELECT token FROM lineage))'
            . ') ORDER BY h.id ASC',
            ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'targets' => $targetCharacterIds],
            ['source' => ParameterType::INTEGER, 'targets' => ArrayParameterType::INTEGER]
        );
        $empty = ['last' => '', 'best' => '', 'worst' => '', 'best_delta' => null, 'worst_delta' => null];
        $folded = [];
        foreach ($rows as $row) {
            $target = (int) $row['target_character_id'];
            $current = $folded[$target] ?? $empty;
            if ($row['checkpoint_token'] === null && $row['kind'] === 'remove') {
                $folded[$target] = $empty;
                continue;
            }
            if (!is_string($row['reason']) || !is_numeric($row['significance'])) {
                continue;
            }
            $folded[$target] = RelationshipProposal::applyAutomaticSignal($current, $row['reason'], (int) $row['significance']);
        }

        return $folded;
    }

    /**
     * Refuses a delta that is not one of the four visible kinds or that carries a value the table would reject.
     */
    private function check(
        int $sourceCharacterId,
        ?int $targetCharacterId,
        string $kind,
        ?int $beforeAffinity,
        ?int $afterAffinity,
        ?string $beforeType,
        ?string $afterType,
        ?string $reason,
        ?int $gameTime,
        ?int $significance = null,
    ): void {
        $reasonLength = $reason === null ? 0 : mb_strlen($reason, 'UTF-8');
        if ($sourceCharacterId < 1
            || ($targetCharacterId !== null && ($targetCharacterId < 1 || $targetCharacterId === $sourceCharacterId))
            || !in_array($kind, ['add', 'remove', 'affinity', 'type'], true)
            || !$this->affinity($beforeAffinity) || !$this->affinity($afterAffinity)
            || !$this->type($beforeType) || !$this->type($afterType)
            || $reasonLength > RelationshipProposal::REASON_MAX_CHARS
            || ($reason === null) !== ($significance === null)
            || ($significance !== null && ($significance === 0 || $significance < -RelationshipProposal::MAX_SIGNIFICANCE || $significance > RelationshipProposal::MAX_SIGNIFICANCE))
            || ($gameTime !== null && $gameTime < 0)
        ) {
            throw new InvalidArgumentException('Invalid relationship change.');
        }
    }

    /**
     * Accepts a missing affinity or one inside the stored range.
     */
    private function affinity(?int $value): bool
    {
        return $value === null || ($value >= -100 && $value <= 100);
    }

    /**
     * Accepts a missing type or one in the stored form.
     */
    private function type(?string $value): bool
    {
        return $value === null || preg_match(self::TYPE_PATTERN, $value) === 1;
    }

    /**
     * Names a player target, a stored NPC, or a target whose row is gone.
     */
    private static function targetName(?int $targetId, mixed $storedName): string
    {
        if ($targetId === null) {
            return 'Player';
        }

        return is_string($storedName) && $storedName !== '' ? $storedName : 'NPC #' . $targetId;
    }

    /**
     * Returns an integer column, or null when the database stored null.
     */
    private static function nullableInt(mixed $value): ?int
    {
        if ($value === null) {
            return null;
        }

        return (int) $value;
    }

    /**
     * Returns a stored timestamp as UTC text.
     */
    private static function createdAt(mixed $value): string
    {
        if ($value instanceof DateTimeInterface) {
            return DateTimeImmutable::createFromInterface($value)
                ->setTimezone(new DateTimeZone('UTC'))
                ->format('Y-m-d\TH:i:s\Z');
        }

        return (new DateTimeImmutable((string) $value, new DateTimeZone('UTC')))
            ->setTimezone(new DateTimeZone('UTC'))
            ->format('Y-m-d\TH:i:s\Z');
    }
}

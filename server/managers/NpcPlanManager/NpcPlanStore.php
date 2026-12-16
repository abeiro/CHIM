<?php

/**
 * Reads and writes NPC plans (core_npc_plan).
 *
 * A plan is one row: its NPC, status, cursor (the step running now), the steps with their progress, the load
 * session it last ran in, the game time it was made, and "release", the game task a step still holds and that
 * must be let go. An active plan per NPC and playthrough is unique; creating a second one is refused unless the
 * caller asks to replace it.
 */
declare(strict_types=1);

namespace Chim\Managers\NpcPlanManager;

use Doctrine\DBAL\Connection;
use Doctrine\DBAL\Exception\UniqueConstraintViolationException;
use InvalidArgumentException;

final class NpcPlanStore
{
    public const ACTIVE = 'active';
    public const FINAL_STATES = ['completed', 'failed', 'cancelled', 'rewound'];

    /** Uses the application connection. */
    public function __construct(private readonly Connection $connection)
    {
    }

    /**
     * Stores a new active plan and returns its id. With $replace an older active plan of the NPC is cancelled first,
     * and its held game task is returned in $replaced so the caller can let it go.
     *
     * @param list<array<string, mixed>> $steps
     * @param array<string, mixed>|null $replaced
     * @throws InvalidArgumentException When the NPC already has an active plan and $replace is false.
     */
    public function create(string $playthroughId, int $characterId, array $steps, int $gamets, string $origin, bool $replace, ?array &$replaced = null): string
    {
        return $this->connection->transactional(function () use ($playthroughId, $characterId, $steps, $gamets, $origin, $replace, &$replaced): string {
            $current = $this->connection->fetchAssociative(
                "SELECT plan_id, release FROM core_npc_plan WHERE playthrough_id = ? AND character_id = ? AND status = 'active' FOR UPDATE",
                [$playthroughId, $characterId]
            );
            if ($current !== false) {
                if (!$replace) {
                    throw new InvalidArgumentException("This NPC already has an active plan ({$current['plan_id']}). Cancel it, or create with replace true.");
                }
                // The replaced plan's held task stays on its row so the worker still lets it go.
                $this->finish((string) $current['plan_id'], 'cancelled', 'replaced');
                $replaced = ['plan_id' => (string) $current['plan_id']];
            }
            $planId = self::uuid();
            try {
                $this->connection->executeStatement(
                    'INSERT INTO core_npc_plan (plan_id, playthrough_id, character_id, status, cursor, steps, created_gamets, origin) '
                    . "VALUES (?, ?, ?, 'active', 0, ?, ?, ?)",
                    [$planId, $playthroughId, $characterId, json_encode($steps, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE), $gamets, $origin]
                );
            } catch (UniqueConstraintViolationException) {
                throw new InvalidArgumentException('This NPC already has an active plan. Cancel it, or create with replace true.');
            }

            return $planId;
        });
    }

    /**
     * Returns one plan, or null.
     *
     * @return array<string, mixed>|null
     */
    public function find(string $planId): ?array
    {
        if (preg_match('/\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/', $planId) !== 1) {
            return null;
        }
        $row = $this->connection->fetchAssociative('SELECT * FROM core_npc_plan WHERE plan_id = ?', [$planId]);

        return $row === false ? null : self::decode($row);
    }

    /**
     * Returns the NPC's newest plan in the playthrough: the active one, else the last one made.
     *
     * @return array<string, mixed>|null
     */
    public function findLatest(string $playthroughId, int $characterId): ?array
    {
        $row = $this->connection->fetchAssociative(
            "SELECT * FROM core_npc_plan WHERE playthrough_id = ? AND character_id = ? ORDER BY status = 'active' DESC, created_at DESC LIMIT 1",
            [$playthroughId, $characterId]
        );

        return $row === false ? null : self::decode($row);
    }

    /**
     * Returns the plans the worker has to look at in this playthrough: active ones and any still holding a game task,
     * least recently advanced first.
     *
     * @return list<array<string, mixed>>
     */
    public function pending(string $playthroughId, int $limit): array
    {
        return array_map(self::decode(...), $this->connection->fetchAllAssociative(
            "SELECT * FROM core_npc_plan WHERE playthrough_id = ? AND (status = 'active' OR release IS NOT NULL) ORDER BY updated_at LIMIT {$limit}",
            [$playthroughId]
        ));
    }

    /** Counts the plans pending() would return. */
    public function countPending(string $playthroughId): int
    {
        return (int) $this->connection->fetchOne(
            "SELECT count(*) FROM core_npc_plan WHERE playthrough_id = ? AND (status = 'active' OR release IS NOT NULL)", [$playthroughId]
        );
    }

    /** Tells whether the NPC has an active plan, so schedules leave it alone. */
    public function hasActive(string $playthroughId, int $characterId): bool
    {
        return $this->connection->fetchOne(
            "SELECT 1 FROM core_npc_plan WHERE playthrough_id = ? AND character_id = ? AND status = 'active'", [$playthroughId, $characterId]
        ) !== false;
    }

    /**
     * Writes a plan's progress: status, cursor, steps, session, created time and held task.
     * Only a row at the same revision is written, so a cancel made meanwhile is never overwritten. False when it moved.
     *
     * @param array<string, mixed> $plan
     */
    public function save(array $plan): bool
    {
        return $this->connection->executeStatement(
            'UPDATE core_npc_plan SET status = ?, cursor = ?, steps = ?, session_id = ?, created_gamets = ?, reason = ?, release = ?, '
            . 'revision = revision + 1, updated_at = now() WHERE plan_id = ? AND revision = ?',
            [
                $plan['status'], $plan['cursor'], json_encode($plan['steps'], JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE),
                $plan['session_id'], $plan['created_gamets'], $plan['reason'],
                $plan['release'] === null ? null : json_encode($plan['release'], JSON_THROW_ON_ERROR),
                $plan['plan_id'], $plan['revision'],
            ]
        ) === 1;
    }

    /** Ends an active plan with a final status and reason; the held task, if any, stays for the worker. False when it was not active. */
    public function finish(string $planId, string $status, ?string $reason): bool
    {
        return $this->connection->executeStatement(
            "UPDATE core_npc_plan SET status = ?, reason = ?, revision = revision + 1, updated_at = now() WHERE plan_id = ? AND status = 'active'",
            [$status, $reason, $planId]
        ) === 1;
    }

    /** Forgets a held task once it was let go, or once a new load made it meaningless. */
    public function clearRelease(string $planId, array $release): void
    {
        $this->connection->executeStatement(
            'UPDATE core_npc_plan SET release = NULL, updated_at = now() WHERE plan_id = ? AND release = ?::jsonb',
            [$planId, json_encode($release, JSON_THROW_ON_ERROR)]
        );
    }

    /**
     * Decodes the JSON columns of one row.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>
     */
    private static function decode(array $row): array
    {
        $row['steps'] = json_decode((string) $row['steps'], true, 512, JSON_THROW_ON_ERROR);
        $row['release'] = $row['release'] === null ? null : json_decode((string) $row['release'], true, 512, JSON_THROW_ON_ERROR);
        $row['cursor'] = (int) $row['cursor'];
        $row['character_id'] = (int) $row['character_id'];
        $row['created_gamets'] = (int) $row['created_gamets'];
        $row['revision'] = (int) $row['revision'];

        return $row;
    }

    /** A random version 4 UUID. */
    private static function uuid(): string
    {
        $bytes = random_bytes(16);
        $bytes[6] = chr((ord($bytes[6]) & 0x0f) | 0x40);
        $bytes[8] = chr((ord($bytes[8]) & 0x3f) | 0x80);

        return vsprintf('%s%s-%s-%s-%s-%s%s%s', str_split(bin2hex($bytes), 4));
    }
}

<?php

/**
 * Stores automatic and plugin director moments and reads scene context.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use Doctrine\DBAL\Connection;
use Doctrine\ORM\EntityManagerInterface;
use JsonException;
use LogicException;

final class DirectorMomentDAO
{
    // Moment states.
    public const OFFERED = 'offered';
    public const CLAIMED = 'claimed';
    public const DECLINED = 'declined';

    private static ?Connection $connection = null;

    /**
     * Uses the connection of the EntityManager shared by every DAO.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$connection = $entityManager->getConnection();
    }

    /**
     * Stores one moment the director acted on.
     *
     * @param list<array<string, mixed>> $roster
     * @throws JsonException
     */
    public static function insertMoment(
        string $id,
        string $playthroughId,
        string $sessionId,
        string $source,
        bool $judged,
        string $status,
        array $roster,
        ?string $direction,
        ?string $reason,
        int $lifetimeSeconds,
    ): void {
        self::connection()->executeStatement(
            'INSERT INTO core_director_moment (id, playthrough_id, session_id, source, judged, status, roster, direction, reason, '
            . 'created_at, expires_at) VALUES (?, ?, ?, ?, ?, ?, CAST(? AS JSONB), ?, ?, clock_timestamp(), '
            . 'clock_timestamp() + make_interval(secs => ?))',
            [
                $id, $playthroughId, $sessionId, $source, $judged, $status,
                json_encode($roster, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES),
                $direction, $reason, $lifetimeSeconds,
            ],
            [
                \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING,
                \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::BOOLEAN,
                \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING,
                \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::INTEGER,
            ]
        );
    }

    /**
     * Whether a moment with this id was already stored.
     */
    public static function momentExists(string $id): bool
    {
        return self::connection()->fetchOne('SELECT 1 FROM core_director_moment WHERE id = ?', [$id]) !== false;
    }

    /**
     * Returns the moment budget counters of a playthrough.
     *
     * `since_last_scene` is the seconds since the newest offered or claimed
     * moment, or null when there is none; `scenes_last_hour` counts those in
     * the last hour; `judgements_last_hour` counts moments a model judged.
     *
     * @return array{since_last_scene: ?float, scenes_last_hour: int, judgements_last_hour: int}
     */
    public static function momentBudget(string $playthroughId): array
    {
        $row = self::connection()->fetchAssociative(
            "SELECT EXTRACT(EPOCH FROM clock_timestamp() - MAX(created_at) FILTER (WHERE status <> 'declined')) AS since_last, "
            . "COUNT(*) FILTER (WHERE status <> 'declined' AND created_at > clock_timestamp() - INTERVAL '1 hour') AS scenes, "
            . "COUNT(*) FILTER (WHERE judged AND created_at > clock_timestamp() - INTERVAL '1 hour') AS judged "
            . "FROM core_director_moment WHERE playthrough_id = ? AND source IN ('judgement', 'plugin')",
            [$playthroughId]
        );

        return [
            'since_last_scene' => $row === false || $row['since_last'] === null ? null : (float) $row['since_last'],
            'scenes_last_hour' => $row === false ? 0 : (int) $row['scenes'],
            'judgements_last_hour' => $row === false ? 0 : (int) $row['judged'],
        ];
    }

    /**
     * Claims one offered, unexpired moment of the load once and returns its roster and direction, or null.
     *
     * @return array{roster: list<array<string, mixed>>, direction: string, source: string}|null
     */
    public static function claimMoment(string $id, string $playthroughId, string $sessionId): ?array
    {
        $row = self::connection()->fetchAssociative(
            "UPDATE core_director_moment SET status = 'claimed', claimed_at = clock_timestamp() "
            . "WHERE id = ? AND playthrough_id = ? AND session_id = ? AND source IN ('judgement', 'plugin') AND status = 'offered' AND expires_at > clock_timestamp() "
            . 'RETURNING roster, direction, source',
            [$id, $playthroughId, $sessionId]
        );
        if ($row === false || !is_string($row['direction'])) {
            return null;
        }
        $roster = json_decode((string) $row['roster'], true);

        return [
            'roster' => is_array($roster) ? array_values($roster) : [],
            'direction' => $row['direction'],
            'source' => (string) $row['source'],
        ];
    }

    /**
     * Seconds since the newest dialogue request of the playthrough that the player started, or null.
     *
     * Unprompted lines and automatic scenes are not the player's. Only the
     * newest 200 requests of the server are read, so the check stays cheap.
     */
    public static function secondsSincePlayerRequest(string $playthroughId): ?float
    {
        $seconds = self::connection()->fetchOne(
            'SELECT EXTRACT(EPOCH FROM clock_timestamp() - MAX(created_at)) FROM ('
            . 'SELECT created_at, input_mode, request_payload->>\'playthrough_id\' AS playthrough_id '
            . 'FROM core_dialogue_request ORDER BY id DESC LIMIT 200) recent '
            . 'WHERE playthrough_id = ? AND input_mode NOT IN '
            . "('companion_comment', 'event_comment', 'npc_bored', 'plugin_comment', 'director_scene_auto')",
            [$playthroughId]
        );

        return $seconds === false || $seconds === null ? null : (float) $seconds;
    }

    /**
     * A legacy plan holds the only channel. Scoped casts reserve their own actors and channels in DirectorScenePlanDAO.
     */
    public static function hasOpenScenePlan(string $playthroughId, string $sessionId): bool
    {
        return self::connection()->fetchOne(
            'SELECT 1 FROM core_director_scene_plan WHERE playthrough_id = ? AND session_id = ? '
            . "AND document->>'conversation_id' IS NULL "
            . "AND (status = 'pending' OR (status = 'published' AND created_at > clock_timestamp() - INTERVAL '2 minutes')) LIMIT 1",
            [$playthroughId, $sessionId]
        ) !== false;
    }

    /**
     * The canonical names of these NPCs, by character id.
     *
     * @param list<int> $characterIds
     * @return array<int, string>
     */
    public static function npcNames(array $characterIds): array
    {
        if ($characterIds === []) {
            return [];
        }
        $placeholders = implode(', ', array_fill(0, count($characterIds), '?'));
        $names = [];
        foreach (self::connection()->fetchAllAssociative(
            "SELECT character_id, canonical_name FROM core_npc WHERE character_id IN ({$placeholders})",
            array_values($characterIds)
        ) as $row) {
            $names[(int) $row['character_id']] = (string) $row['canonical_name'];
        }

        return $names;
    }

    /**
     * The name of the location of the playthrough's newest event that has one, or null.
     */
    public static function currentLocationName(string $playthroughId): ?string
    {
        $name = self::connection()->fetchOne(
            'SELECT l.name FROM core_context_event e JOIN core_location l ON l.location_id = e.location_id '
            . 'WHERE e.playthrough_id = ? AND e.location_id IS NOT NULL ORDER BY e.gamets DESC, e.id DESC LIMIT 1',
            [$playthroughId]
        );

        return is_string($name) ? $name : null;
    }

    /**
     * The short narrative text of the playthrough's newest public events, newest first, for a director judgement.
     *
     * @return list<string>
     */
    public static function recentEventTexts(string $playthroughId, int $limit): array
    {
        $rows = self::connection()->fetchFirstColumn(
            "SELECT LEFT(COALESCE(payload->>'text', ''), 200) FROM core_context_event WHERE playthrough_id = ? "
            . "AND event_type IN ('location', 'npc.action', 'player.action', 'time.skip') "
            . "AND COALESCE(payload->>'text', '') <> '' ORDER BY gamets DESC, id DESC LIMIT ?",
            [$playthroughId, max(1, min(20, $limit))],
            [\Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::INTEGER]
        );

        return array_values(array_map('strval', $rows));
    }

    /**
     * The configured connection.
     */
    private static function connection(): Connection
    {
        return self::$connection ?? throw new LogicException('DirectorMomentDAO is not configured; call Database::boot() first.');
    }
}

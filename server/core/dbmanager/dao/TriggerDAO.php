<?php

/**
 * Stores trigger rules, their fires and the automatic director's moments.
 *
 * Rules are global configuration. A fire and a moment belong to one load of a
 * playthrough: the session id is kept on every row and every read of waiting
 * work names it, so a load never replays a fire or a moment. Times are the
 * database's wall clock. Cooldowns are checked and a fire is written under one
 * advisory lock per rule, so two requests cannot both pass the same cooldown.
 * PostgreSQL only. managers/TriggerManager/README.md describes the fields.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Doctrine\DBAL\Connection;
use Doctrine\ORM\EntityManagerInterface;
use JsonException;
use LogicException;

final class TriggerDAO
{
    // Fire states.
    public const WAITING = 'waiting';
    public const USED = 'used';
    public const DONE = 'done';
    public const DROPPED = 'dropped';

    // Moment states.
    public const OFFERED = 'offered';
    public const CLAIMED = 'claimed';
    public const DECLINED = 'declined';

    private const RULE_COLUMNS = 'id, name, enabled, trigger_on, conditions, npc_character_id, location_text, hour_from, hour_to, '
        . 'chance, cooldown_seconds, cooldown_scope, priority, action, action_text, wait_seconds, created_at, updated_at';

    private static ?Connection $connection = null;

    /**
     * Uses the connection of the EntityManager shared by every DAO.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$connection = $entityManager->getConnection();
    }

    /**
     * Returns every rule, highest priority first, then by id.
     *
     * @return list<array<string, mixed>>
     */
    public static function listRules(): array
    {
        return array_map(
            self::ruleRow(...),
            self::connection()->fetchAllAssociative('SELECT ' . self::RULE_COLUMNS . ' FROM core_trigger_rule ORDER BY priority DESC, id')
        );
    }

    /**
     * Returns the enabled rules for one trigger name, highest priority first.
     *
     * @return list<array<string, mixed>>
     */
    public static function enabledRules(string $trigger): array
    {
        return array_map(self::ruleRow(...), self::connection()->fetchAllAssociative(
            'SELECT ' . self::RULE_COLUMNS . ' FROM core_trigger_rule WHERE enabled AND trigger_on = ? ORDER BY priority DESC, id',
            [$trigger]
        ));
    }

    /**
     * Returns one rule, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function findRule(int $id): ?array
    {
        $row = self::connection()->fetchAssociative('SELECT ' . self::RULE_COLUMNS . ' FROM core_trigger_rule WHERE id = ?', [$id]);

        return $row === false ? null : self::ruleRow($row);
    }

    /**
     * Counts the stored rules.
     */
    public static function countRules(): int
    {
        return (int) self::connection()->fetchOne('SELECT COUNT(*) FROM core_trigger_rule');
    }

    /**
     * Stores a new rule from checked values (TriggerRuleDefinition::normalize()) and returns its id.
     *
     * @param array<string, mixed> $rule
     */
    public static function insertRule(array $rule): int
    {
        return (int) self::connection()->fetchOne(
            'INSERT INTO core_trigger_rule (name, enabled, trigger_on, conditions, npc_character_id, location_text, hour_from, hour_to, '
            . 'chance, cooldown_seconds, cooldown_scope, priority, action, action_text, wait_seconds, created_at, updated_at) '
            . 'VALUES (?, ?, ?, CAST(? AS JSONB), ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, clock_timestamp(), clock_timestamp()) RETURNING id',
            self::ruleParameters($rule),
            self::ruleTypes()
        );
    }

    /**
     * Replaces a rule's values with checked ones; false when it does not exist.
     *
     * @param array<string, mixed> $rule
     */
    public static function updateRule(int $id, array $rule): bool
    {
        $parameters = self::ruleParameters($rule);
        $parameters[] = $id;
        $types = self::ruleTypes();
        $types[] = \Doctrine\DBAL\ParameterType::INTEGER;

        return self::connection()->executeStatement(
            'UPDATE core_trigger_rule SET name = ?, enabled = ?, trigger_on = ?, conditions = CAST(? AS JSONB), npc_character_id = ?, '
            . 'location_text = ?, hour_from = ?, hour_to = ?, chance = ?, cooldown_seconds = ?, cooldown_scope = ?, priority = ?, '
            . 'action = ?, action_text = ?, wait_seconds = ?, updated_at = clock_timestamp() WHERE id = ?',
            $parameters,
            $types
        ) === 1;
    }

    /**
     * Deletes a rule and its fires; false when it did not exist.
     */
    public static function deleteRule(int $id): bool
    {
        return self::connection()->executeStatement('DELETE FROM core_trigger_rule WHERE id = ?', [$id]) === 1;
    }

    /**
     * Returns when each rule last fired, by rule id, as ISO 8601 text.
     *
     * @return array<int, string>
     */
    public static function lastFired(): array
    {
        $last = [];
        foreach (self::connection()->fetchAllAssociative(
            "SELECT rule_id, to_char(MAX(created_at) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS at "
            . 'FROM core_trigger_fire GROUP BY rule_id'
        ) as $row) {
            $last[(int) $row['rule_id']] = (string) $row['at'];
        }

        return $last;
    }

    /**
     * Stores one fire unless the rule fired for the same cooldown key within its cooldown; returns the fire id or null.
     *
     * A waiting fire expires after $waitSeconds; a fire stored in another
     * status ($status DONE for a task) expires at once. The check and the
     * write hold one advisory lock per rule.
     */
    public static function recordFire(
        int $ruleId,
        int $cooldownSeconds,
        string $playthroughId,
        string $sessionId,
        string $cooldownKey,
        ?int $characterId,
        ?int $eventId,
        string $action,
        string $text,
        int $priority,
        int $waitSeconds,
        string $status = self::WAITING,
        ?string $reason = null,
    ): ?int {
        $connection = self::connection();

        return $connection->transactional(static function (Connection $connection) use (
            $ruleId, $cooldownSeconds, $playthroughId, $sessionId, $cooldownKey, $characterId, $eventId, $action, $text, $priority,
            $waitSeconds, $status, $reason
        ): ?int {
            $connection->executeStatement("SELECT pg_advisory_xact_lock(hashtext('chevo.trigger_fire'), ?)", [$ruleId]);
            if ($cooldownSeconds > 0) {
                $recent = $connection->fetchOne(
                    'SELECT 1 FROM core_trigger_fire WHERE rule_id = ? AND cooldown_key = ? '
                    . 'AND created_at > clock_timestamp() - make_interval(secs => ?) LIMIT 1',
                    [$ruleId, $cooldownKey, $cooldownSeconds]
                );
                if ($recent !== false) {
                    return null;
                }
            }
            $wait = $status === self::WAITING ? $waitSeconds : 0;

            return (int) $connection->fetchOne(
                'INSERT INTO core_trigger_fire (rule_id, playthrough_id, session_id, cooldown_key, character_id, event_id, action, text, '
                . 'priority, status, reason, created_at, expires_at, used_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, clock_timestamp(), '
                . 'clock_timestamp() + make_interval(secs => ?), CASE WHEN ? THEN NULL ELSE clock_timestamp() END) RETURNING id',
                [
                    $ruleId, $playthroughId, $sessionId, $cooldownKey, $characterId, $eventId, $action, $text, $priority, $status,
                    $reason, $wait, $status === self::WAITING,
                ],
                [
                    \Doctrine\DBAL\ParameterType::INTEGER, \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING,
                    \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::INTEGER, \Doctrine\DBAL\ParameterType::INTEGER,
                    \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::INTEGER,
                    \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::INTEGER,
                    \Doctrine\DBAL\ParameterType::BOOLEAN,
                ]
            );
        });
    }

    /**
     * Sets the outcome of a fire after its action ran (DONE or DROPPED with a reason).
     */
    public static function settleFire(int $id, string $status, ?string $reason): void
    {
        self::connection()->executeStatement(
            'UPDATE core_trigger_fire SET status = ?, reason = ?, used_at = clock_timestamp() WHERE id = ?',
            [$status, $reason, $id]
        );
    }

    /**
     * Returns the waiting, unexpired fires of one load for the given actions, best first, without claiming them.
     *
     * Best is the highest priority, then the oldest. Waiting fires of this
     * playthrough that have expired are marked dropped first.
     *
     * @param list<string> $actions
     * @return list<array<string, mixed>>
     */
    public static function waitingFires(string $playthroughId, string $sessionId, array $actions): array
    {
        if ($actions === []) {
            return [];
        }
        $connection = self::connection();
        self::dropStaleFires($connection, $playthroughId, $sessionId);
        $placeholders = implode(', ', array_fill(0, count($actions), '?'));
        $rows = $connection->fetchAllAssociative(
            'SELECT id, rule_id, character_id, action, text, priority FROM core_trigger_fire '
            . "WHERE playthrough_id = ? AND session_id = ? AND status = 'waiting' AND expires_at > clock_timestamp() "
            . "AND action IN ({$placeholders}) ORDER BY priority DESC, created_at, id LIMIT 20",
            array_merge([$playthroughId, $sessionId], $actions)
        );

        return array_map(static fn (array $row): array => [
            'id' => (int) $row['id'],
            'rule_id' => (int) $row['rule_id'],
            'character_id' => $row['character_id'] === null ? null : (int) $row['character_id'],
            'action' => (string) $row['action'],
            'text' => (string) $row['text'],
            'priority' => (int) $row['priority'],
        ], $rows);
    }

    /**
     * Takes the best waiting, unexpired fire of the load for one action and returns its text, or null.
     *
     * Expired fires and fires of an earlier load are dropped first. Runs in its
     * own transaction, which is a savepoint inside a caller's transaction, so a
     * failure here never aborts the caller's work.
     */
    public static function claimBestWaiting(string $playthroughId, string $sessionId, string $action, string $reason): ?string
    {
        return self::connection()->transactional(static function (Connection $connection) use ($playthroughId, $sessionId, $action, $reason): ?string {
            self::dropStaleFires($connection, $playthroughId, $sessionId);
            $text = $connection->fetchOne(
                "UPDATE core_trigger_fire SET status = 'used', reason = ?, used_at = clock_timestamp() WHERE id = ("
                . "SELECT id FROM core_trigger_fire WHERE playthrough_id = ? AND session_id = ? AND status = 'waiting' "
                . 'AND action = ? AND expires_at > clock_timestamp() ORDER BY priority DESC, created_at, id LIMIT 1 '
                . 'FOR UPDATE SKIP LOCKED) RETURNING text',
                [$reason, $playthroughId, $sessionId, $action]
            );

            return is_string($text) ? $text : null;
        });
    }

    /**
     * Marks dropped the playthrough's waiting fires that have expired or belong to another load, before any fire is spent.
     */
    private static function dropStaleFires(Connection $connection, string $playthroughId, string $sessionId): void
    {
        $connection->executeStatement(
            "UPDATE core_trigger_fire SET status = 'dropped', reason = 'expired', used_at = clock_timestamp() "
            . "WHERE playthrough_id = ? AND status = 'waiting' AND (expires_at <= clock_timestamp() OR session_id <> ?)",
            [$playthroughId, $sessionId]
        );
    }

    /**
     * Marks one waiting, unexpired fire of the load used; false when another request took it or it expired.
     */
    public static function useFire(int $id, string $playthroughId, string $sessionId, string $reason): bool
    {
        return self::connection()->executeStatement(
            "UPDATE core_trigger_fire SET status = 'used', reason = ?, used_at = clock_timestamp() "
            . "WHERE id = ? AND playthrough_id = ? AND session_id = ? AND status = 'waiting' AND expires_at > clock_timestamp()",
            [$reason, $id, $playthroughId, $sessionId]
        ) === 1;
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
        ?int $fireId,
        bool $judged,
        string $status,
        array $roster,
        ?string $direction,
        ?string $reason,
        int $lifetimeSeconds,
    ): void {
        self::connection()->executeStatement(
            'INSERT INTO core_director_moment (id, playthrough_id, session_id, source, fire_id, judged, status, roster, direction, reason, '
            . 'created_at, expires_at) VALUES (?, ?, ?, ?, ?, ?, ?, CAST(? AS JSONB), ?, ?, clock_timestamp(), '
            . 'clock_timestamp() + make_interval(secs => ?))',
            [
                $id, $playthroughId, $sessionId, $source, $fireId, $judged, $status,
                json_encode($roster, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES),
                $direction, $reason, $lifetimeSeconds,
            ],
            [
                \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::STRING,
                \Doctrine\DBAL\ParameterType::STRING, \Doctrine\DBAL\ParameterType::INTEGER, \Doctrine\DBAL\ParameterType::BOOLEAN,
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
            . 'FROM core_director_moment WHERE playthrough_id = ?',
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
     * @return array{roster: list<array<string, mixed>>, direction: string, source: string, fire_id: ?int}|null
     */
    public static function claimMoment(string $id, string $playthroughId, string $sessionId): ?array
    {
        $row = self::connection()->fetchAssociative(
            "UPDATE core_director_moment SET status = 'claimed', claimed_at = clock_timestamp() "
            . "WHERE id = ? AND playthrough_id = ? AND session_id = ? AND status = 'offered' AND expires_at > clock_timestamp() "
            . 'RETURNING roster, direction, source, fire_id',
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
            'fire_id' => $row['fire_id'] === null ? null : (int) $row['fire_id'],
        ];
    }

    /**
     * Returns the newest fires and moments for the activity list, newest first.
     *
     * @return array{fires: list<array<string, mixed>>, moments: list<array<string, mixed>>}
     */
    public static function recentActivity(int $limit): array
    {
        $limit = max(1, min(200, $limit));
        $time = "to_char(%s AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')";
        $fires = self::connection()->fetchAllAssociative(
            'SELECT f.id, f.rule_id, r.name AS rule_name, f.playthrough_id, f.character_id, f.event_id, f.action, f.text, f.status, f.reason, '
            . sprintf($time, 'f.created_at') . ' AS created_at, ' . sprintf($time, 'f.used_at') . ' AS used_at '
            . 'FROM core_trigger_fire f JOIN core_trigger_rule r ON r.id = f.rule_id ORDER BY f.created_at DESC, f.id DESC LIMIT ?',
            [$limit],
            [\Doctrine\DBAL\ParameterType::INTEGER]
        );
        $moments = self::connection()->fetchAllAssociative(
            'SELECT id, playthrough_id, source, fire_id, judged, status, roster, direction, reason, '
            . sprintf($time, 'created_at') . ' AS created_at, ' . sprintf($time, 'claimed_at') . ' AS claimed_at '
            . 'FROM core_director_moment ORDER BY created_at DESC LIMIT ?',
            [$limit],
            [\Doctrine\DBAL\ParameterType::INTEGER]
        );

        return [
            'fires' => array_map(static fn (array $row): array => [
                'id' => (int) $row['id'],
                'rule_id' => (int) $row['rule_id'],
                'rule_name' => (string) $row['rule_name'],
                'playthrough_id' => (string) $row['playthrough_id'],
                'character_id' => $row['character_id'] === null ? null : (int) $row['character_id'],
                'event_id' => $row['event_id'] === null ? null : (int) $row['event_id'],
                'action' => (string) $row['action'],
                'text' => (string) $row['text'],
                'status' => (string) $row['status'],
                'reason' => $row['reason'],
                'created_at' => $row['created_at'],
                'used_at' => $row['used_at'],
            ], $fires),
            'moments' => array_map(static function (array $row): array {
                $roster = json_decode((string) $row['roster'], true);

                return [
                    'id' => (string) $row['id'],
                    'playthrough_id' => (string) $row['playthrough_id'],
                    'source' => (string) $row['source'],
                    'fire_id' => $row['fire_id'] === null ? null : (int) $row['fire_id'],
                    'judged' => (bool) $row['judged'],
                    'status' => (string) $row['status'],
                    'roster' => is_array($roster) ? $roster : [],
                    'direction' => $row['direction'],
                    'reason' => $row['reason'],
                    'created_at' => $row['created_at'],
                    'claimed_at' => $row['claimed_at'],
                ];
            }, $moments),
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
     * Whether a Director scene of this load is being planned, or was published in the last two minutes and may still play.
     */
    public static function hasOpenScenePlan(string $playthroughId, string $sessionId): bool
    {
        return self::connection()->fetchOne(
            'SELECT 1 FROM core_director_scene_plan WHERE playthrough_id = ? AND session_id = ? '
            . "AND (status = 'pending' OR (status = 'published' AND created_at > clock_timestamp() - INTERVAL '2 minutes')) LIMIT 1",
            [$playthroughId, $sessionId]
        ) !== false;
    }

    /**
     * The registered NPCs by name, at most $limit, for the rule editor's NPC picker.
     *
     * @return list<array{character_id: int, name: string}>
     */
    public static function npcChoices(int $limit): array
    {
        return array_map(
            static fn (array $row): array => ['character_id' => (int) $row['character_id'], 'name' => (string) $row['canonical_name']],
            self::connection()->fetchAllAssociative(
                "SELECT character_id, canonical_name FROM core_npc WHERE canonical_name <> '' ORDER BY lower(canonical_name), character_id LIMIT ?",
                [max(1, min(5000, $limit))],
                [\Doctrine\DBAL\ParameterType::INTEGER]
            )
        );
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
     * The name of a catalog location, or null.
     */
    public static function locationName(int $locationId): ?string
    {
        $name = self::connection()->fetchOne('SELECT name FROM core_location WHERE location_id = ?', [$locationId]);

        return is_string($name) ? $name : null;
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
     * Turns a stored rule row into typed values.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>
     */
    private static function ruleRow(array $row): array
    {
        $conditions = json_decode((string) $row['conditions'], true);

        return [
            'id' => (int) $row['id'],
            'name' => (string) $row['name'],
            'enabled' => (bool) $row['enabled'],
            'trigger' => (string) $row['trigger_on'],
            'conditions' => is_array($conditions) ? array_values($conditions) : [],
            'npc_character_id' => $row['npc_character_id'] === null ? null : (int) $row['npc_character_id'],
            'location_text' => $row['location_text'] === null ? null : (string) $row['location_text'],
            'hour_from' => $row['hour_from'] === null ? null : (int) $row['hour_from'],
            'hour_to' => $row['hour_to'] === null ? null : (int) $row['hour_to'],
            'chance' => (int) $row['chance'],
            'cooldown_seconds' => (int) $row['cooldown_seconds'],
            'cooldown_scope' => (string) $row['cooldown_scope'],
            'priority' => (int) $row['priority'],
            'action' => (string) $row['action'],
            'action_text' => (string) $row['action_text'],
            'wait_seconds' => (int) $row['wait_seconds'],
        ];
    }

    /**
     * The insert and update parameters of a checked rule, in column order.
     *
     * @param array<string, mixed> $rule
     * @return list<mixed>
     */
    private static function ruleParameters(array $rule): array
    {
        return [
            $rule['name'],
            $rule['enabled'],
            $rule['trigger'],
            json_encode($rule['conditions'], JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES),
            $rule['npc_character_id'],
            $rule['location_text'],
            $rule['hour_from'],
            $rule['hour_to'],
            $rule['chance'],
            $rule['cooldown_seconds'],
            $rule['cooldown_scope'],
            $rule['priority'],
            $rule['action'],
            $rule['action_text'],
            $rule['wait_seconds'],
        ];
    }

    /**
     * The parameter types matching ruleParameters().
     *
     * @return list<\Doctrine\DBAL\ParameterType>
     */
    private static function ruleTypes(): array
    {
        $string = \Doctrine\DBAL\ParameterType::STRING;
        $integer = \Doctrine\DBAL\ParameterType::INTEGER;

        return [$string, \Doctrine\DBAL\ParameterType::BOOLEAN, $string, $string, $integer, $string, $integer, $integer, $integer, $integer,
            $string, $integer, $string, $string, $integer];
    }

    /**
     * The configured connection.
     */
    private static function connection(): Connection
    {
        return self::$connection ?? throw new LogicException('TriggerDAO is not configured; call Database::boot() first.');
    }
}

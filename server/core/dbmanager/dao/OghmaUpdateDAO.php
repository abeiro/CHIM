<?php

/**
 * Reads the active playthrough's dynamic Oghma appends and lets an author suppress, restore or add one.
 *
 * Appends are never edited: text and tags stay as written, and an author
 * only hides one (suppressed) or shows it again (active). A manual append is
 * written for the active playthrough at its current game time (addManual());
 * loading an earlier save keeps it, as it is the player's decision, not a game event.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Chevo\Core\Entities\System\OghmaValues;
use Doctrine\DBAL\ArrayParameterType;
use Doctrine\DBAL\Connection;
use Doctrine\ORM\EntityManagerInterface;
use LogicException;

final class OghmaUpdateDAO
{
    public const STATUS_ACTIVE = 'active';
    public const STATUS_SUPPRESSED = 'suppressed';
    // Appends merged into one article at most; older ones beyond this are not read for a prompt.
    private const MAX_PER_TOPIC = 20;
    // Gameplay knows edges read for one article at most: two levels of the largest name cap.
    private const MAX_KNOWS_PER_TOPIC = 512;
    private const MAX_LIST = 200;
    // listActive() kind that lists who-knows-whom edges and facts together, leaving out rumor steps (folded into their fact).
    public const KIND_LEARNED = 'learned';

    private static ?EntityManagerInterface $entityManager = null;

    /**
     * Configures the shared DAO with the application's EntityManager.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$entityManager = $entityManager;
    }

    /**
     * Returns the active appends of the active playthrough for the given topics, oldest first per topic.
     *
     * "dated" says whether the append's game time is when it happened: true for a manual append and for one whose
     * milestone the game reported as it happened (live). A milestone first found by a load snapshot was reached
     * at some unknown earlier time, so its appends carry the load's time and are not dated.
     *
     * $quest takes the Quest Dynamic Oghma appends (rule, manual and model), $gameplay the Gameplay Dynamic Oghma
     * rows. A gameplay fact carries "audience": the tags of the readers it has reached, its own and those of its
     * spread steps; any other append has none (null) and is read like the article. Spread steps are folded into
     * their fact and never returned. Gameplay knows edges (a name tag, no text) are counted apart from the
     * MAX_PER_TOPIC appends with text, so names never push facts out.
     *
     * @param list<string> $topics
     * @return array<string, list<array{basic_text: ?string, basic_tags: ?string, advanced_text: ?string, advanced_tags: ?string, gamets: int, dated: bool, audience: ?list<string>}>>
     */
    public static function activeFor(array $topics, bool $quest = true, bool $gameplay = false): array
    {
        if ($topics === [] || (!$quest && !$gameplay)) {
            return [];
        }
        $sources = [];
        if ($quest) {
            array_push($sources, 'rule', 'manual', 'model');
        }
        if ($gameplay) {
            $sources[] = 'gameplay';
        }
        $rows = self::connection()->fetchAllAssociative(
            'SELECT topic, basic_text, basic_tags, advanced_text, advanced_tags, gamets, dated, audience FROM ('
            . 'SELECT u.topic, u.basic_text, u.basic_tags, u.advanced_text, u.advanced_tags, u.gamets, u.gametm, u.update_id, '
            . "(u.milestone_id IS NULL OR m.detected_by = 'live') AS dated, "
            . "CASE WHEN u.gameplay_kind = 'fact' THEN concat_ws(',', u.audience_tags, (SELECT string_agg(s.audience_tags, ',') "
            . "FROM core_oghma_update s WHERE s.parent_update_id = u.update_id AND s.gameplay_kind = 'spread' AND s.status = 'active')) END AS audience, "
            . "COALESCE(u.gameplay_kind = 'knows', false) AS knows, "
            . "row_number() OVER (PARTITION BY u.topic, COALESCE(u.gameplay_kind = 'knows', false) "
            . 'ORDER BY u.gamets DESC, u.gametm DESC, u.update_id DESC) AS newest '
            . 'FROM core_oghma_update u JOIN core_playthrough p ON p.playthrough_id = u.playthrough_id AND p.active '
            . 'LEFT JOIN core_game_milestone m ON m.milestone_id = u.milestone_id '
            . "WHERE u.status = 'active' AND u.topic IN (:topics) AND u.source IN (:sources) "
            . "AND u.gameplay_kind IS DISTINCT FROM 'spread') d "
            . 'WHERE d.newest <= CASE WHEN d.knows THEN ' . self::MAX_KNOWS_PER_TOPIC . ' ELSE ' . self::MAX_PER_TOPIC . ' END'
            . ' ORDER BY topic, gamets, gametm, update_id',
            ['topics' => $topics, 'sources' => $sources],
            ['topics' => ArrayParameterType::STRING, 'sources' => ArrayParameterType::STRING]
        );
        $byTopic = [];
        foreach ($rows as $row) {
            $byTopic[(string) $row['topic']][] = [
                'basic_text' => self::text($row['basic_text']),
                'basic_tags' => self::text($row['basic_tags']),
                'advanced_text' => self::text($row['advanced_text']),
                'advanced_tags' => self::text($row['advanced_tags']),
                'gamets' => (int) $row['gamets'],
                'dated' => (bool) $row['dated'],
                'audience' => $row['audience'] === null ? null : OghmaValues::parseTags((string) $row['audience']),
            ];
        }

        return $byTopic;
    }

    /**
     * Returns the game time of the active playthrough's newest recorded event, or null when it has none.
     *
     * Used as "now" to word how long ago an append happened when the caller has no request game time.
     */
    public static function latestEventGamets(): ?int
    {
        $value = self::connection()->fetchOne(
            'SELECT MAX(e.gamets) FROM core_context_event e JOIN core_playthrough p ON p.playthrough_id = e.playthrough_id AND p.active'
        );

        return $value === null || $value === false ? null : (int) $value;
    }

    /**
     * Lists the active playthrough's appends, newest first, with the milestone that caused each.
     *
     * $system narrows to Quest Dynamic Oghma ('quest': rule, manual and model) or Gameplay Dynamic Oghma
     * ('gameplay'); $kind to one gameplay kind (knows, fact, spread). A gameplay row also carries its kind, its
     * audience tags, the fact a spread step widens, and why it was written (the rule and its counts, never text).
     * $query matches the topic, the text and the tags, ignoring case. "total" counts every matching row. Kind
     * KIND_LEARNED lists knows and fact rows together; each fact carries its rumor steps under "spread".
     *
     * @return array{playthrough_id: ?string, items: list<array<string, mixed>>, has_more: bool, total: int}
     */
    public static function listActive(?string $topic, ?string $status, int $limit, int $offset, ?string $system = null, ?string $kind = null, ?string $query = null): array
    {
        $limit = max(1, min(self::MAX_LIST, $limit));
        $connection = self::connection();
        $playthrough = $connection->fetchOne('SELECT playthrough_id FROM core_playthrough WHERE active');
        if (!is_string($playthrough)) {
            return ['playthrough_id' => null, 'items' => [], 'has_more' => false, 'total' => 0];
        }
        $where = 'u.playthrough_id = :playthrough';
        $parameters = ['playthrough' => $playthrough];
        if ($topic !== null) {
            $where .= ' AND u.topic = :topic';
            $parameters['topic'] = $topic;
        }
        if ($status !== null) {
            $where .= ' AND u.status = :status';
            $parameters['status'] = $status;
        }
        if ($system === 'quest') {
            $where .= " AND u.source <> 'gameplay'";
        } elseif ($system === 'gameplay') {
            $where .= " AND u.source = 'gameplay'";
        }
        if ($kind === self::KIND_LEARNED) {
            $where .= " AND u.gameplay_kind IN ('knows', 'fact')";
        } elseif ($kind !== null) {
            $where .= ' AND u.gameplay_kind = :kind';
            $parameters['kind'] = $kind;
        }
        if ($query !== null && trim($query) !== '') {
            $where .= " AND concat_ws(' ', u.topic, u.basic_text, u.advanced_text, u.basic_tags, u.advanced_tags, u.audience_tags) ILIKE :query";
            $parameters['query'] = '%' . addcslashes(trim($query), '%_\\') . '%';
        }
        $total = (int) $connection->fetchOne("SELECT COUNT(*) FROM core_oghma_update u WHERE {$where}", $parameters);
        $rows = $connection->fetchAllAssociative(
            'SELECT u.update_id, u.topic, u.basic_text, u.basic_tags, u.advanced_text, u.advanced_tags, u.source, u.rule_id, '
            . 'u.gameplay_kind, u.audience_tags, u.parent_update_id, u.provenance, '
            . "CASE WHEN u.gameplay_kind = 'fact' THEN (SELECT json_agg(json_build_object('step', s.provenance ->> 'step', 'tags', s.audience_tags, "
            . "'gamets', s.gamets, 'status', s.status) ORDER BY s.gamets, s.update_id) FROM core_oghma_update s "
            . "WHERE s.parent_update_id = u.update_id AND s.gameplay_kind = 'spread') END AS spread, "
            . 'u.status, u.gamets, m.kind, m.subject_plugin, m.subject_form_id, m.subject_editor_id, m.stage, m.log_entry, m.detected_by '
            . 'FROM core_oghma_update u LEFT JOIN core_game_milestone m ON m.milestone_id = u.milestone_id '
            . "WHERE {$where} ORDER BY u.gamets DESC, u.update_id DESC LIMIT " . ($limit + 1) . ' OFFSET ' . max(0, $offset),
            $parameters
        );
        $items = array_map(static fn (array $row): array => [
            'update_id' => (int) $row['update_id'],
            'topic' => (string) $row['topic'],
            'basic_text' => self::text($row['basic_text']),
            'basic_tags' => self::text($row['basic_tags']),
            'advanced_text' => self::text($row['advanced_text']),
            'advanced_tags' => self::text($row['advanced_tags']),
            'source' => (string) $row['source'],
            'rule_id' => self::text($row['rule_id']),
            'status' => (string) $row['status'],
            'gamets' => (int) $row['gamets'],
            'gameplay' => $row['gameplay_kind'] === null ? null : [
                'kind' => (string) $row['gameplay_kind'],
                'audience' => self::text($row['audience_tags']),
                'parent_update_id' => $row['parent_update_id'] === null ? null : (int) $row['parent_update_id'],
                'reason' => self::gameplayReason($row['provenance']),
                'spread' => self::spreadSteps($row['spread']),
            ],
            'milestone' => $row['kind'] === null ? null : [
                'kind' => (string) $row['kind'],
                'plugin' => (string) $row['subject_plugin'],
                'form_id' => (string) $row['subject_form_id'],
                'editor_id' => self::text($row['subject_editor_id']),
                'stage' => $row['stage'] === null ? null : (int) $row['stage'],
                'log_entry' => $row['log_entry'] === null ? null : (int) $row['log_entry'],
                'detected_by' => (string) $row['detected_by'],
            ],
        ], array_slice($rows, 0, $limit));

        return ['playthrough_id' => $playthrough, 'items' => $items, 'has_more' => count($rows) > $limit, 'total' => $total];
    }

    /**
     * Suppresses or restores one append of the active playthrough; returns false when there is no such append.
     */
    public static function setStatus(int $updateId, string $status): bool
    {
        if (!in_array($status, [self::STATUS_ACTIVE, self::STATUS_SUPPRESSED], true)) {
            throw new LogicException('Only active and suppressed can be set.');
        }

        return self::connection()->executeStatement(
            'UPDATE core_oghma_update u SET status = :status FROM core_playthrough p '
            . "WHERE u.update_id = :id AND p.playthrough_id = u.playthrough_id AND p.active AND u.status IN ('active', 'suppressed')",
            ['status' => $status, 'id' => $updateId]
        ) === 1;
    }

    /**
     * Adds one manual append to the active playthrough at its current game time; returns its ID, or null without a playthrough.
     *
     * The current game time is the later of the playthrough's newest recorded event and its last load: a load
     * discards the events after it, so a save from an abandoned later branch never dates the append. A
     * playthrough with neither uses its last save, else 0. The insert holds the playthrough row like every
     * timeline write, so an append added while a save is loading cannot survive the rewind.
     *
     * @param array{topic: string, basic_text: ?string, basic_tags: ?string, advanced_text: ?string, advanced_tags: ?string} $append
     */
    public static function addManual(array $append): ?int
    {
        $playthroughId = self::connection()->fetchOne('SELECT playthrough_id FROM core_playthrough WHERE active');
        if (!is_string($playthroughId)) {
            return null;
        }
        $outcome = PlaythroughDAO::withActivePlaythrough($playthroughId, static function () use ($playthroughId, $append): ?int {
            $id = self::connection()->fetchOne(
                'INSERT INTO core_oghma_update (playthrough_id, gamets, gametm, topic, basic_text, basic_tags, advanced_text, advanced_tags, source) '
                . 'SELECT p.playthrough_id, COALESCE(NULLIF(GREATEST('
                . '(SELECT MAX(e.gamets) FROM core_context_event e WHERE e.playthrough_id = p.playthrough_id), p.last_loaded_gamets), 0), '
                . 'p.last_saved_gamets, 0), 0, :topic, :basicText, :basicTags, '
                . ":advancedText, :advancedTags, 'manual' FROM core_playthrough p WHERE p.playthrough_id = :playthrough AND p.active RETURNING update_id",
                [
                    'playthrough' => $playthroughId,
                    'topic' => $append['topic'],
                    'basicText' => $append['basic_text'],
                    'basicTags' => $append['basic_tags'],
                    'advancedText' => $append['advanced_text'],
                    'advancedTags' => $append['advanced_tags'],
                ]
            );

            return $id === false ? null : (int) $id;
        }, true);

        return $outcome['outcome'] === PlaythroughDAO::ACCEPTED ? $outcome['result'] : null;
    }

    /**
     * Returns a fact's rumor steps as listActive() reads them: step, audience tags, game time and status, oldest first.
     *
     * @return list<array{step: string, tags: string, gamets: int, status: string}>
     */
    private static function spreadSteps(mixed $json): array
    {
        $decoded = is_string($json) ? json_decode($json, true) : null;
        if (!is_array($decoded)) {
            return [];
        }

        return array_values(array_map(static fn (array $step): array => [
            'step' => (string) ($step['step'] ?? ''),
            'tags' => (string) ($step['tags'] ?? ''),
            'gamets' => (int) ($step['gamets'] ?? 0),
            'status' => (string) ($step['status'] ?? ''),
        ], array_filter($decoded, 'is_array')));
    }

    /**
     * Returns why a gameplay row was written, from its provenance: the rule and its scalar details, nothing else.
     *
     * @return array<string, int|string|bool|null>
     */
    private static function gameplayReason(mixed $provenance): array
    {
        $decoded = is_string($provenance) ? json_decode($provenance, true) : null;
        if (!is_array($decoded)) {
            return [];
        }
        $reason = [];
        foreach (['rule', 'days', 'step', 'death', 'crime', 'place', 'subject_topic', 'with', 'change_id', 'bounty_delta'] as $key) {
            $value = $decoded[$key] ?? null;
            if (is_scalar($value)) {
                $reason[$key] = $value;
            }
        }

        return $reason;
    }

    /**
     * Returns a stored text, or null.
     */
    private static function text(mixed $value): ?string
    {
        return $value === null ? null : (string) $value;
    }

    /**
     * Returns the connection behind the shared EntityManager.
     */
    private static function connection(): Connection
    {
        return (self::$entityManager ?? throw new LogicException('Database::boot() must be called first.'))->getConnection();
    }
}

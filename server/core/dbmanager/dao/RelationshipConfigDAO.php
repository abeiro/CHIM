<?php

/**
 * Reads and replaces the relationship an author configured for one directed character pair in one playthrough.
 *
 * A row is found only by its exact key (playthrough, source character, target
 * character); there is no fallback to another playthrough, to the reverse
 * direction or to names. Rows are kept when a load or a delete removes their
 * characters or playthrough, and stay readable and editable by that key; the
 * answer then says which of the three no longer exist. Edits take no timeline
 * lock and never change the save and load lock order:
 * - an existing row locks only itself (FOR NO KEY UPDATE), so it waits for
 *   nothing a save, load or NPC change holds;
 * - creating a row, or removing a pair that has no row yet, first takes FOR
 *   KEY SHARE on the playthrough, then on both characters in ascending ID
 *   order with NOWAIT. A character that a load or a delete is changing makes
 *   that answer busy at once instead of waiting, so the two can never wait
 *   for each other. Only the playthrough lock may wait, for a save or load
 *   of that playthrough, and nothing is held while it does.
 * Removing a stored row locks only that row, resets its authored fields and
 * keeps the next revision as a tombstone so the revision cannot be reused.
 * Clearing one source's outgoing rows takes pg_advisory_xact_lock(hashtext(playthrough), source)
 * before locking those rows in target_character_id order. An insert into that
 * same outgoing scope takes the same advisory lock before it writes, and a
 * move takes it before locking the old row. Those locks do not include the
 * playthrough or the NPCs, and a clear does not delete checkpoint rows.
 * Stored configuration is author data, not proof that the characters are in
 * the playthrough or know each other; dialogue must check that separately.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Doctrine\DBAL\Connection;
use Doctrine\DBAL\Exception\DriverException;
use Doctrine\DBAL\ParameterType;
use Doctrine\ORM\EntityManagerInterface;
use InvalidArgumentException;
use JsonException;
use LogicException;
use RuntimeException;

final class RelationshipConfigDAO
{
    public const ACCEPTED = 'accepted';
    public const REJECTED = 'rejected';

    // The longest texts, in characters (Unicode code points).
    public const RELATION_DETAIL_MAX_LENGTH = 512;
    public const CUSTOM_INFO_MAX_LENGTH = 4096;
    public const PRIVATE_NOTES_MAX_LENGTH = 4096;

    public const AFFINITY_MIN = -100;
    public const AFFINITY_MAX = 100;
    public const DEFAULT_AFFINITY = 0;
    public const DEFAULT_TYPE = 'neutral';

    // The relationship types of HerikaServer's RelationshipManager::TYPES (5fe38b7), stored as written.
    public const TYPES = [
        'romantic', 'platonic', 'familial', 'professional', 'rival', 'enemy', 'neutral',
        'nemesis', 'estranged', 'transactional', 'protective', 'indebted', 'fanatical',
        'mentor', 'student', 'servant', 'client', 'patron', 'crush', 'ex',
        'betrayed', 'suspicious', 'admirer', 'jealous', 'fearful', 'obsessed',
        'awed', 'contempt', 'pitying', 'grateful', 'curious', 'dismissive',
    ];

    // Words accepted for a type and stored as the type they name (RelationshipManager::TYPE_ALIASES).
    public const TYPE_ALIASES = [
        'romance' => 'romantic',
        'marriage' => 'romantic',
        'married' => 'romantic',
        'lover' => 'romantic',
        'lovers' => 'romantic',
        'betrayal' => 'betrayed',
        'enemies' => 'enemy',
    ];

    // An author's own type, in the form the previous server accepted; it is never trimmed or lowercased.
    private const CUSTOM_TYPE_PATTERN = '/\A[a-z][a-z0-9_-]{0,49}\z/';

    // Every edit sends all of these, and nothing else.
    private const FIELDS = [
        'relation_detail',
        'custom_info',
        'private_notes',
        'automatic_updates_locked',
        'baseline_affinity',
        'baseline_type',
    ];

    private const TEXT_LIMITS = [
        'relation_detail' => self::RELATION_DETAIL_MAX_LENGTH,
        'custom_info' => self::CUSTOM_INFO_MAX_LENGTH,
        'private_notes' => self::PRIVATE_NOTES_MAX_LENGTH,
    ];

    // Authored memory summaries stored as their own JSON object, never as detail, custom info or private notes.
    public const SIGNAL_TEXT_MAX_LENGTH = 240;
    public const SIGNAL_KEYS = ['last', 'best', 'worst', 'best_delta', 'worst_delta'];
    public const EMPTY_SIGNALS = [
        'last' => '',
        'best' => '',
        'worst' => '',
        'best_delta' => null,
        'worst_delta' => null,
    ];
    private const EMPTY_SIGNALS_JSON = '{"last":"","best":"","worst":"","best_delta":null,"worst_delta":null}';

    // The stored columns of a full view.
    private const COLUMNS = [
        'relation_detail',
        'custom_info',
        'private_notes',
        'automatic_updates_locked',
        'baseline_affinity',
        'baseline_type',
        'signals',
        'revision',
        'affinity_baseline_revision',
        'type_baseline_revision',
        'created_at',
        'updated_at',
    ];

    // The stored columns that may reach a prompt: private_notes is left out on purpose, and so is the lock flag.
    private const PROMPT_SAFE_COLUMNS = [
        'relation_detail',
        'custom_info',
        'baseline_affinity',
        'baseline_type',
        'revision',
    ];

    // Bounds of one prompt read: candidate targets asked for, stored pairs returned, and authored
    // characters (code points) kept per pair and in total, the ellipsis of a cut included.
    public const PROMPT_MAX_TARGETS = 8;
    public const PROMPT_MAX_PAIRS = 4;
    public const PROMPT_PAIR_TEXT_MAX = 500;
    public const PROMPT_TEXT_TOTAL_MAX = 2000;
    public const PROMPT_NAME_MAX = 100;
    // Marks text that was cut; it counts as one character of the limit it was cut to.
    public const PROMPT_ELLIPSIS = '…';

    // Only the canonical lowercase form; PostgreSQL would also accept braces, upper case or no dashes.
    private const UUID_PATTERN = '/\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/';
    // core_npc.character_id is an INTEGER.
    private const CHARACTER_ID_MAX = 2147483647;
    // PostgreSQL's lock_not_available, raised by NOWAIT; DBAL has no exception class of its own for it.
    private const LOCK_NOT_AVAILABLE = '55P03';

    private static ?self $instance = null;

    /**
     * Creates a DAO connected to the shared EntityManager.
     */
    private function __construct(private readonly EntityManagerInterface $entityManager)
    {
    }

    /**
     * Configures the shared DAO instance.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$instance = new self($entityManager);
    }

    /**
     * Returns the configuration of exactly this directed pair in exactly this playthrough, private notes included.
     *
     * A stored row is returned even when its characters or playthrough no
     * longer exist. A pair never configured reads as the defaults at revision
     * 0 when the playthrough and both characters exist; otherwise it is
     * not_found. Either way 'exists' tells which of the three exist now. It
     * reads in one statement and locks nothing.
     *
     * @return array{outcome: string, reason?: string, config?: array<string, mixed>, exists: array{playthrough: bool, source_character: bool, target_character: bool}}
     * @throws InvalidArgumentException When the key is invalid.
     */
    public static function read(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId): array
    {
        $dao = self::getInstance();
        $dao->checkKey($playthroughId, $sourceCharacterId, $targetCharacterId);

        return $dao->readWith(self::COLUMNS, $playthroughId, $sourceCharacterId, $targetCharacterId);
    }

    /**
     * Returns the same answer as read() without private_notes or the lock flag, for text that may reach a prompt.
     *
     * The query never selects private_notes. This is not permission to use
     * the configuration: whoever builds a prompt must still check that the
     * characters, the playthrough and what the speaker may know are the
     * current ones, and use nothing when 'exists' reports one missing.
     *
     * @return array{outcome: string, reason?: string, config?: array<string, mixed>, exists: array{playthrough: bool, source_character: bool, target_character: bool}}
     * @throws InvalidArgumentException When the key is invalid.
     */
    public static function readPromptSafe(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId): array
    {
        $dao = self::getInstance();
        $dao->checkKey($playthroughId, $sourceCharacterId, $targetCharacterId);

        return $dao->readWith(self::PROMPT_SAFE_COLUMNS, $playthroughId, $sourceCharacterId, $targetCharacterId);
    }

    /**
     * Returns how the source character sees each of the given targets, as bounded prompt-safe text, in one statement.
     *
     * Only stored rows whose playthrough is the active one and is exactly
     * $playthroughId, and whose source and target NPCs both exist with
     * metadata.active the JSON boolean true, are returned; any other pair,
     * the reverse direction and orphan rows give nothing. A row whose
     * prompt-safe fields are all at their defaults is skipped, so notes or
     * the lock flag alone never produce a pair. Pairs follow the order of
     * $targetCharacterIds, at most PROMPT_MAX_PAIRS of them. Each pair keeps
     * at most PROMPT_PAIR_TEXT_MAX characters of relation_detail and then
     * custom_info, cut with PROMPT_ELLIPSIS, and the target name is cut to
     * PROMPT_NAME_MAX characters. private_notes and the lock flag are never
     * selected. It reads without locks or a transaction of its own.
     *
     * @param list<int> $targetCharacterIds Different targets, at most PROMPT_MAX_TARGETS, none of them the source.
     * @return list<array{target_character_id: int, target_name: string, relation_detail: string, custom_info: string, baseline_affinity: int, baseline_type: string, truncated: bool}>
     * @throws InvalidArgumentException When the playthrough, the source or a target is invalid, or there are too many targets.
     */
    public static function readForPrompt(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterIds): array
    {
        $dao = self::getInstance();
        if (!is_array($targetCharacterIds) || !array_is_list($targetCharacterIds)) {
            throw new InvalidArgumentException('The target character IDs must be a list.');
        }
        if (count($targetCharacterIds) > self::PROMPT_MAX_TARGETS) {
            throw new InvalidArgumentException('At most ' . self::PROMPT_MAX_TARGETS . ' target characters can be read for a prompt.');
        }
        if ($targetCharacterIds === []) {
            return [];
        }
        foreach ($targetCharacterIds as $targetCharacterId) {
            $dao->checkKey($playthroughId, $sourceCharacterId, $targetCharacterId);
        }
        if (count(array_unique($targetCharacterIds)) !== count($targetCharacterIds)) {
            throw new InvalidArgumentException('The target character IDs must be different.');
        }

        // One candidate row per target with its position, so the answer keeps the order it was asked in.
        $candidates = [];
        $parameters = ['playthrough' => $playthroughId, 'source' => $sourceCharacterId];
        $types = ['source' => ParameterType::INTEGER];
        foreach ($targetCharacterIds as $position => $targetCharacterId) {
            $candidates[] = "(CAST(:target{$position} AS INTEGER), {$position})";
            $parameters["target{$position}"] = $targetCharacterId;
            $types["target{$position}"] = ParameterType::INTEGER;
        }
        // Both NPCs must be active now: a strict JSON true, as activation sets it, never the text "true".
        $activeNpc = static fn (string $alias): string => "jsonb_typeof({$alias}.metadata) = 'object' "
            . "AND {$alias}.metadata -> 'active' = 'true'::jsonb";
        $rows = $dao->connection()->fetchAllAssociative(
            'SELECT c.target_character_id, left(t.canonical_name, ' . (self::PROMPT_NAME_MAX + 1) . ') AS target_name, '
            . 'c.relation_detail, c.custom_info, c.baseline_affinity, c.baseline_type '
            . 'FROM (VALUES ' . implode(', ', $candidates) . ') AS candidate (target_character_id, position) '
            . 'JOIN core_relationship_config c ON c.playthrough_id = :playthrough AND c.source_character_id = :source '
            . 'AND c.target_character_id = candidate.target_character_id '
            . 'JOIN core_playthrough p ON p.playthrough_id = c.playthrough_id AND p.active '
            . 'JOIN core_npc s ON s.character_id = c.source_character_id AND ' . $activeNpc('s') . ' '
            . 'JOIN core_npc t ON t.character_id = c.target_character_id AND ' . $activeNpc('t') . ' '
            . "WHERE c.removed_at_revision IS NULL AND NOT (c.relation_detail = '' AND c.custom_info = '' "
            . 'AND c.baseline_affinity = ' . self::DEFAULT_AFFINITY . " AND c.baseline_type = '" . self::DEFAULT_TYPE . "') "
            . 'ORDER BY candidate.position LIMIT ' . self::PROMPT_MAX_PAIRS,
            $parameters,
            $types
        );

        return $dao->boundPairs($rows);
    }

    /**
     * Returns how the source character sees every target it has a relationship with, as bounded prompt-safe text.
     *
     * The same rows, filters and limits as readForPrompt(), without naming
     * the targets: every stored pair of the source in $playthroughId that
     * would show in a prompt, ordered by target character ID, at most
     * PROMPT_MAX_PAIRS of them. Background workers use it to see an NPC's
     * own relationships. private_notes and the lock flag are never selected.
     * It reads without locks or a transaction of its own.
     *
     * @return list<array{target_character_id: int, target_name: string, relation_detail: string, custom_info: string, baseline_affinity: int, baseline_type: string, truncated: bool}>
     * @throws InvalidArgumentException When the playthrough or the source is invalid.
     */
    public static function readForSource(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        $dao = self::getInstance();
        if (!is_string($playthroughId) || preg_match(self::UUID_PATTERN, $playthroughId) !== 1) {
            throw new InvalidArgumentException('The playthrough ID must be a lowercase UUID.');
        }
        if (!is_int($sourceCharacterId) || $sourceCharacterId < 1 || $sourceCharacterId > self::CHARACTER_ID_MAX) {
            throw new InvalidArgumentException('The source character ID must be a positive integer.');
        }
        // Both NPCs must be active now, exactly as readForPrompt() requires.
        $activeNpc = static fn (string $alias): string => "jsonb_typeof({$alias}.metadata) = 'object' "
            . "AND {$alias}.metadata -> 'active' = 'true'::jsonb";
        $rows = $dao->connection()->fetchAllAssociative(
            'SELECT c.target_character_id, left(t.canonical_name, ' . (self::PROMPT_NAME_MAX + 1) . ') AS target_name, '
            . 'c.relation_detail, c.custom_info, c.baseline_affinity, c.baseline_type '
            . 'FROM core_relationship_config c '
            . 'JOIN core_playthrough p ON p.playthrough_id = c.playthrough_id AND p.active '
            . 'JOIN core_npc s ON s.character_id = c.source_character_id AND ' . $activeNpc('s') . ' '
            . 'JOIN core_npc t ON t.character_id = c.target_character_id AND ' . $activeNpc('t') . ' '
            . 'WHERE c.playthrough_id = :playthrough AND c.source_character_id = :source '
            . 'AND c.target_character_id <> c.source_character_id '
            . "AND NOT (c.relation_detail = '' AND c.custom_info = '' "
            . 'AND c.baseline_affinity = ' . self::DEFAULT_AFFINITY . " AND c.baseline_type = '" . self::DEFAULT_TYPE . "') "
            . 'ORDER BY c.target_character_id LIMIT ' . self::PROMPT_MAX_PAIRS,
            ['playthrough' => $playthroughId, 'source' => $sourceCharacterId],
            ['source' => ParameterType::INTEGER]
        );

        return $dao->boundPairs($rows);
    }

    /**
     * Cuts prompt rows to the per-pair and total text budgets and returns them as pairs, in their order.
     *
     * @param list<array<string, mixed>> $rows
     * @return list<array{target_character_id: int, target_name: string, relation_detail: string, custom_info: string, baseline_affinity: int, baseline_type: string, truncated: bool}>
     */
    private function boundPairs(array $rows): array
    {
        $pairs = [];
        $budgetLeft = self::PROMPT_TEXT_TOTAL_MAX;
        foreach ($rows as $row) {
            [$detail, $info, $truncated] = $this->cutAuthoredText(
                (string) $row['relation_detail'],
                (string) $row['custom_info'],
                min(self::PROMPT_PAIR_TEXT_MAX, $budgetLeft)
            );
            $budgetLeft -= mb_strlen($detail, 'UTF-8') + mb_strlen($info, 'UTF-8');
            $pairs[] = [
                'target_character_id' => (int) $row['target_character_id'],
                'target_name' => $this->cutText((string) $row['target_name'], self::PROMPT_NAME_MAX),
                'relation_detail' => $detail,
                'custom_info' => $info,
                'baseline_affinity' => (int) $row['baseline_affinity'],
                'baseline_type' => (string) $row['baseline_type'],
                'truncated' => $truncated,
            ];
        }

        return $pairs;
    }

    /**
     * Pages stored outgoing rows for one playthrough and source, without selecting private notes.
     *
     * The playthrough and the source character must exist. Rows are that
     * source's stored view only, ordered by target_character_id, which the
     * primary key (playthrough_id, source_character_id, target_character_id)
     * already indexes. An explicit removal is hidden. An ordinary row at
     * affinity 0, notes-only included, stays. A missing target stays, labeled
     * "NPC #{id}". Nothing is locked. not_found leaves the rows unread by the caller.
     *
     * @return array{outcome: string, reason?: string, exists?: array{playthrough: bool, source_character: bool}, items?: list<array{target_character_id: int, target_name: string, affinity: int, relation_type: string, relation_detail: string, signals: array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}}>, total?: int}
     * @throws InvalidArgumentException When the playthrough or the source character ID is invalid.
     */
    public static function listOutgoing(mixed $playthroughId, mixed $sourceCharacterId, int $limit, int $offset): array
    {
        $dao = self::getInstance();
        $dao->checkScope($playthroughId, $sourceCharacterId);
        $rows = $dao->connection()->fetchAllAssociative(
            'SELECT EXISTS (SELECT 1 FROM core_playthrough p WHERE p.playthrough_id = :playthrough) AS playthrough_exists, '
            . 'EXISTS (SELECT 1 FROM core_npc s WHERE s.character_id = :source) AS source_exists, '
            . 'page.target_character_id, page.target_name, page.baseline_affinity, page.baseline_type, page.relation_detail, page.signals, '
            . 'counts.total '
            . 'FROM (SELECT COUNT(*) AS total FROM core_relationship_config '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND removed_at_revision IS NULL) counts '
            . 'LEFT JOIN LATERAL ('
            . 'SELECT c.target_character_id, t.canonical_name AS target_name, c.baseline_affinity, c.baseline_type, c.relation_detail, c.signals '
            . 'FROM core_relationship_config c '
            . 'LEFT JOIN core_npc t ON t.character_id = c.target_character_id '
            . 'WHERE c.playthrough_id = :playthrough AND c.source_character_id = :source AND c.removed_at_revision IS NULL '
            . 'ORDER BY c.target_character_id '
            . 'LIMIT :limit OFFSET :offset'
            . ') page ON true',
            ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'limit' => $limit, 'offset' => $offset],
            ['source' => ParameterType::INTEGER, 'limit' => ParameterType::INTEGER, 'offset' => ParameterType::INTEGER]
        );
        if ($rows === []) {
            throw new RuntimeException('relationship_storage_failed');
        }
        $exists = [
            'playthrough' => (bool) $rows[0]['playthrough_exists'],
            'source_character' => (bool) $rows[0]['source_exists'],
        ];
        if (in_array(false, $exists, true)) {
            return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
        }

        $items = [];
        foreach ($rows as $row) {
            if ($row['target_character_id'] === null) {
                continue;
            }
            $targetId = (int) $row['target_character_id'];
            $items[] = [
                'target_character_id' => $targetId,
                'target_name' => is_string($row['target_name']) ? $row['target_name'] : 'NPC #' . $targetId,
                'affinity' => (int) $row['baseline_affinity'],
                'relation_type' => (string) $row['baseline_type'],
                'relation_detail' => (string) $row['relation_detail'],
                'signals' => $dao->decodeSignals($row['signals']),
            ];
        }
        $projected = (new RelationshipChangeDAO($dao->connection()))->automaticSignals(
            $playthroughId,
            $sourceCharacterId,
            array_column($items, 'target_character_id')
        );
        foreach ($items as $index => $item) {
            $automatic = $projected[$item['target_character_id']] ?? self::EMPTY_SIGNALS;
            $items[$index]['automatic_signals'] = $automatic;
            $items[$index]['effective_signals'] = $dao->effectiveSignals($item['signals'], $automatic);
        }

        return ['outcome' => self::ACCEPTED, 'items' => $items, 'total' => (int) $rows[0]['total'], 'exists' => $exists];
    }

    /**
     * Returns the ten newest committed visible changes for this exact playthrough and source.
     *
     * Nothing is written. Automatic rows from a checkpoint that is not on the applied lineage are omitted.
     * Private notes, authored detail and dialogue are not selected.
     * not_found means the playthrough or the source character does not exist; rows for
     * a missing scope are left unread by the caller. An empty history is accepted.
     *
     * @return array{outcome: string, reason?: string, exists?: array{playthrough: bool, source_character: bool}, items?: list<array<string, mixed>>}
     * @throws InvalidArgumentException When the playthrough or the source character ID is invalid.
     */
    public static function listHistory(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        $dao = self::getInstance();
        $dao->checkScope($playthroughId, $sourceCharacterId);
        $exists = $dao->scopeExists($playthroughId, $sourceCharacterId);
        if (in_array(false, $exists, true)) {
            return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
        }

        return [
            'outcome' => self::ACCEPTED,
            'items' => (new RelationshipChangeDAO($dao->connection()))->listRecent($playthroughId, $sourceCharacterId),
            'exists' => $exists,
        ];
    }

    /**
     * Keeps relation_detail and then custom_info within $limit characters together, marking a cut with the ellipsis.
     *
     * The ellipsis counts towards the limit, so the result is never longer
     * than $limit, and whatever is cut or left out ends the kept text with
     * it. Text is cut on code points, before any escaping.
     *
     * @return array{0: string, 1: string, 2: bool} The kept detail, the kept info, and whether anything was cut.
     */
    private function cutAuthoredText(string $detail, string $info, int $limit): array
    {
        $detailLength = mb_strlen($detail, 'UTF-8');
        if ($detailLength + mb_strlen($info, 'UTF-8') <= $limit) {
            return [$detail, $info, false];
        }
        if ($limit <= 0) {
            return ['', '', true];
        }
        // The detail alone fills the limit: it ends in the ellipsis even when it fits exactly, so the left-out info is marked.
        if ($detailLength >= $limit) {
            return [mb_substr($detail, 0, $limit - 1, 'UTF-8') . self::PROMPT_ELLIPSIS, '', true];
        }

        return [$detail, $this->cutText($info, $limit - $detailLength), true];
    }

    /**
     * Cuts text to at most $limit characters, its last one the ellipsis when anything was removed.
     */
    private function cutText(string $text, int $limit): string
    {
        if (mb_strlen($text, 'UTF-8') <= $limit) {
            return $text;
        }

        return mb_substr($text, 0, $limit - 1, 'UTF-8') . self::PROMPT_ELLIPSIS;
    }

    /**
     * Replaces all six authored fields of the pair when $expectedRevision is still its revision.
     *
     * Every value is checked as given before the database is touched, and an
     * invalid one throws: no trimming, case change, truncation or type
     * conversion. A type alias is stored as the type it names. Then, in one
     * transaction:
     * - a stored row is locked alone, even when its characters or playthrough
     *   are gone. Another revision is stale_revision, even for the same
     *   values; the same values are accepted with changed false and nothing
     *   written; otherwise the revision moves on by one, and each baseline
     *   marker takes the new revision only when its own value changed;
     * - a missing row needs the playthrough and both characters to exist
     *   (not_found otherwise), then an expected revision of 0. The defaults
     *   are accepted without writing; other values create the row at
     *   revision 1. A creation that lost a race is stale_revision.
     * A character being changed by a load or a delete makes a creation busy:
     * nothing was written and the edit can be sent again.
     *
     * $fields holds exactly relation_detail, custom_info and private_notes
     * (strings), automatic_updates_locked (bool), baseline_affinity (int) and
     * baseline_type (string).
     *
     * @return array{outcome: string, changed?: bool, reason?: string, retryable?: bool, config?: array<string, mixed>, exists?: array{playthrough: bool, source_character: bool, target_character: bool}}
     * @throws InvalidArgumentException When the key, a field or the revision is invalid.
     */
    public static function update(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId, mixed $fields, mixed $expectedRevision): array
    {
        $dao = self::getInstance();
        $dao->checkKey($playthroughId, $sourceCharacterId, $targetCharacterId);
        if (!is_array($fields)) {
            throw new InvalidArgumentException('The relationship fields must be an array of all six fields.');
        }
        $signals = null;
        if (array_key_exists('signals', $fields)) {
            $signals = $dao->checkSignals($fields['signals']);
            unset($fields['signals']);
        }
        $values = $dao->checkFields($fields);
        if ($signals !== null) {
            $values['signals'] = $signals;
        }
        if (!is_int($expectedRevision) || $expectedRevision < 0) {
            throw new InvalidArgumentException('The expected relationship revision must be a non-negative integer.');
        }
        $key = ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'target' => $targetCharacterId];

        try {
            return $dao->connection()->transactional(static function () use ($dao, $key, $values, $expectedRevision): array {
                $row = $dao->lockStoredRow($key);
                if ($row !== false) {
                    return $dao->editStored($key, $dao->view($key, $row), $values, $expectedRevision);
                }

                return $dao->createMissing($key, $values, $expectedRevision);
            });
        } catch (DriverException $exception) {
            // transactional() has already rolled back, so nothing of this edit was written.
            if ($exception->getSQLState() !== self::LOCK_NOT_AVAILABLE) {
                throw $exception;
            }

            return ['outcome' => self::REJECTED, 'reason' => 'busy', 'retryable' => true];
        }
    }

    /**
     * Tombstones the pair when $expectedRevision is still its revision, keeping that revision from being reused.
     *
     * A stored row is locked alone, the same way an edit is. Its six fields
     * return to the defaults, and the revision and both baseline markers all
     * become the next revision, which is also stored as the removal revision.
     * An older gameplay override matches a baseline marker only when it is
     * still that marker, so it cannot apply to this reset. The row stays, so
     * a later edit cannot succeed at revision 0. Removing the tombstone again
     * at its current revision writes nothing. A pair that was never stored
     * writes nothing when the expected revision is 0; the creation locks are
     * taken first so this cannot race a new row into revision 0. A character
     * held by a load or a delete answers busy, and nothing is written.
     *
     * @return array{outcome: string, changed?: bool, reason?: string, retryable?: bool, config?: array<string, mixed>, exists?: array{playthrough: bool, source_character: bool, target_character: bool}}
     * @throws InvalidArgumentException When the key or the revision is invalid.
     */
    public static function remove(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId, mixed $expectedRevision): array
    {
        $dao = self::getInstance();
        $dao->checkKey($playthroughId, $sourceCharacterId, $targetCharacterId);
        if (!is_int($expectedRevision) || $expectedRevision < 0) {
            throw new InvalidArgumentException('The expected relationship revision must be a non-negative integer.');
        }
        $key = ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'target' => $targetCharacterId];

        try {
            return $dao->connection()->transactional(static function () use ($dao, $key, $expectedRevision): array {
                $row = $dao->lockStoredRow($key);
                if ($row !== false) {
                    return $dao->removeStored($key, $dao->view($key, $row), $expectedRevision);
                }

                return $dao->removeMissing($key, $expectedRevision);
            });
        } catch (DriverException $exception) {
            if ($exception->getSQLState() !== self::LOCK_NOT_AVAILABLE) {
                throw $exception;
            }

            return ['outcome' => self::REJECTED, 'reason' => 'busy', 'retryable' => true];
        }
    }

    /**
     * Tombstones every current outgoing row of one playthrough and source, in one transaction.
     *
     * Current means removed_at_revision is still null, including rows outside
     * any list page. The playthrough and the source character must exist.
     * Incoming rows, other sources and other playthroughs are not locked or
     * written. An existing tombstone is locked so a revival waits, then left
     * unchanged. Each current row is passed through removeStored(), so its
     * revision and both baseline markers move together and the row stays.
     * When any current revision cannot move, nothing is written. Checkpoint
     * rows are not read or deleted.
     *
     * The advisory lock is taken before the row locks. An insert into this
     * same outgoing scope takes that lock before it writes, so it either
     * commits before the scan or waits until this clear commits. An ordinary
     * edit of a row already stored here locks only that row; this clear waits
     * for it and then tombstones the committed row. This method does not lock
     * core_playthrough or core_npc.
     *
     * @return array{outcome: string, removed_count?: int, reason?: string, exists?: array{playthrough: bool, source_character: bool}}
     * @throws InvalidArgumentException When the playthrough or the source character ID is invalid.
     */
    public static function clearOutgoing(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        $dao = self::getInstance();
        $dao->checkScope($playthroughId, $sourceCharacterId);

        return $dao->connection()->transactional(static function () use ($dao, $playthroughId, $sourceCharacterId): array {
            $exists = $dao->scopeExists($playthroughId, $sourceCharacterId);
            if (in_array(false, $exists, true)) {
                return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
            }
            // Held until commit, and taken by every insert into this outgoing scope before that insert writes.
            $dao->lockOutgoingScope($playthroughId, $sourceCharacterId);
            $rows = $dao->lockScopeRows($playthroughId, $sourceCharacterId);
            $current = [];
            foreach ($rows as $row) {
                if ($row['removed_at_revision'] !== null) {
                    continue;
                }
                if ((int) $row['revision'] === PHP_INT_MAX) {
                    return ['outcome' => self::REJECTED, 'reason' => 'revision_exhausted', 'exists' => $exists];
                }
                $current[] = $row;
            }
            $removed = 0;
            foreach ($current as $row) {
                $key = ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'target' => (int) $row['target_character_id']];
                $result = $dao->removeStored($key, $dao->view($key, $row), (int) $row['revision']);
                if ($result['outcome'] !== self::ACCEPTED || $result['changed'] !== true) {
                    throw new RuntimeException('A locked relationship row could not be removed.');
                }
                $removed++;
            }

            return ['outcome' => self::ACCEPTED, 'removed_count' => $removed, 'exists' => $exists];
        });
    }

    /**
     * Moves one stored directed pair onto another target in the same playthrough and source, in one transaction.
     *
     * The source row must be at $expectedRevision and not removed. The destination
     * character must already be a core_npc row. An existing configuration row for
     * the destination, including a tombstone, is left untouched. The new row keeps
     * the authored fields and signals. Its revision and baseline markers start at 1. The old key
     * becomes a tombstone at the next revision, so its baseline markers move and
     * an older gameplay override cannot start again. Checkpoint rows are not
     * rewritten. A character held by a load or a delete answers busy.
     *
     * @return array{outcome: string, changed?: bool, reason?: string, retryable?: bool, config?: array<string, mixed>, previous?: array<string, mixed>, exists?: array{playthrough: bool, source_character: bool, target_character: bool}}
     * @throws InvalidArgumentException When the key, the destination or the revision is invalid.
     */
    public static function retarget(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId, mixed $destinationCharacterId, mixed $expectedRevision): array
    {
        $dao = self::getInstance();
        $dao->checkKey($playthroughId, $sourceCharacterId, $targetCharacterId);
        if (!is_int($destinationCharacterId) || $destinationCharacterId < 1 || $destinationCharacterId > self::CHARACTER_ID_MAX) {
            throw new InvalidArgumentException('The destination character ID must be a positive integer.');
        }
        if ($destinationCharacterId === $sourceCharacterId) {
            throw new InvalidArgumentException('A relationship needs two different characters.');
        }
        if ($destinationCharacterId === $targetCharacterId) {
            throw new InvalidArgumentException('The destination character is already this pair\'s target.');
        }
        if (!is_int($expectedRevision) || $expectedRevision < 0) {
            throw new InvalidArgumentException('The expected relationship revision must be a non-negative integer.');
        }
        $key = ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'target' => $targetCharacterId];

        try {
            return $dao->connection()->transactional(
                static fn (): array => $dao->retargetLocked($key, $destinationCharacterId, $expectedRevision)
            );
        } catch (DriverException $exception) {
            if ($exception->getSQLState() !== self::LOCK_NOT_AVAILABLE) {
                throw $exception;
            }

            return ['outcome' => self::REJECTED, 'reason' => 'busy', 'retryable' => true];
        }
    }

    /**
     * Moves a locked source row, or reports why a missing one cannot be moved.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @return array<string, mixed>
     */
    private function retargetLocked(array $key, int $destinationCharacterId, int $expectedRevision): array
    {
        $destinationKey = ['playthrough' => $key['playthrough'], 'source' => $key['source'], 'target' => $destinationCharacterId];
        // Hold the new pair's playthrough and character keys before locking the old pair.
        $destinationExists = $this->lockCreationScope($destinationKey);
        if (in_array(false, $destinationExists, true)) {
            return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $destinationExists];
        }

        // Before the source row is locked, so a clear that already holds this scope lock cannot be waiting on that row.
        $this->lockOutgoingScope($key['playthrough'], $key['source']);
        $row = $this->lockStoredRow($key);
        if ($row === false) {
            return $this->retargetMissing($key, $expectedRevision);
        }
        $current = $this->view($key, $row);
        $exists = $this->existence($key);
        if ($current['revision'] !== $expectedRevision) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $current, 'exists' => $exists];
        }
        if ($current['removed'] === true) {
            return ['outcome' => self::REJECTED, 'reason' => 'removed', 'config' => $current, 'exists' => $exists];
        }
        if ($current['revision'] === PHP_INT_MAX) {
            return ['outcome' => self::REJECTED, 'reason' => 'revision_exhausted', 'config' => $current, 'exists' => $exists];
        }

        $occupied = $this->connection()->fetchAssociative(
            'SELECT revision FROM core_relationship_config '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND target_character_id = :target',
            $destinationKey,
            ['source' => ParameterType::INTEGER, 'target' => ParameterType::INTEGER]
        );
        if ($occupied !== false) {
            return ['outcome' => self::REJECTED, 'reason' => 'target_exists', 'config' => $current, 'exists' => $exists];
        }

        // A new key starts at revision 1. Baselines at 1 keep old default (revision 0) gameplay from attaching.
        $inserted = $this->connection()->fetchAssociative(
            'INSERT INTO core_relationship_config (playthrough_id, source_character_id, target_character_id, relation_detail, '
            . 'custom_info, private_notes, automatic_updates_locked, baseline_affinity, baseline_type, revision, '
            . 'affinity_baseline_revision, type_baseline_revision, signals, created_at, updated_at) '
            . 'SELECT playthrough_id, source_character_id, :destination, relation_detail, custom_info, private_notes, '
            . 'automatic_updates_locked, baseline_affinity, baseline_type, 1, 1, '
            . '1, signals, NOW(), NOW() '
            . 'FROM core_relationship_config '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND target_character_id = :target '
            . 'AND revision = :expected AND removed_at_revision IS NULL '
            . 'ON CONFLICT (playthrough_id, source_character_id, target_character_id) DO NOTHING '
            . 'RETURNING ' . $this->storedColumns(),
            $key + ['destination' => $destinationCharacterId, 'expected' => $expectedRevision],
            [
                'source' => ParameterType::INTEGER,
                'target' => ParameterType::INTEGER,
                'destination' => ParameterType::INTEGER,
                'expected' => ParameterType::INTEGER,
            ]
        );
        if ($inserted === false) {
            return ['outcome' => self::REJECTED, 'reason' => 'target_exists', 'config' => $current, 'exists' => $exists];
        }

        $revision = $current['revision'] + 1;
        $tombstone = $this->connection()->fetchAssociative(
            'UPDATE core_relationship_config SET relation_detail = \'\', custom_info = \'\', private_notes = \'\', '
            . 'automatic_updates_locked = false, baseline_affinity = 0, baseline_type = \'neutral\', '
            . 'revision = :revision, affinity_baseline_revision = :revision, type_baseline_revision = :revision, '
            . 'removed_at_revision = :revision, signals = CAST(:signals AS jsonb), updated_at = NOW() '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND target_character_id = :target '
            . 'AND revision = :expected AND removed_at_revision IS NULL '
            . 'RETURNING ' . $this->storedColumns(),
            $key + ['revision' => $revision, 'expected' => $expectedRevision, 'signals' => self::EMPTY_SIGNALS_JSON],
            [
                'source' => ParameterType::INTEGER,
                'target' => ParameterType::INTEGER,
                'revision' => ParameterType::INTEGER,
                'expected' => ParameterType::INTEGER,
            ]
        );
        if ($tombstone === false) {
            throw new RuntimeException('A locked relationship row could not be retargeted.');
        }
        $this->recordAuthored($key, 'remove', $current['baseline_affinity'], null, $current['baseline_type'], null);
        $moved = $this->view($destinationKey, $inserted);
        $this->recordAuthored(
            $destinationKey,
            'add',
            null,
            $moved['baseline_affinity'],
            null,
            $moved['baseline_type']
        );

        return [
            'outcome' => self::ACCEPTED,
            'changed' => true,
            'config' => $this->view($destinationKey, $inserted),
            'previous' => $this->view($key, $tombstone),
            'exists' => $destinationExists,
        ];
    }

    /**
     * Refuses to move a pair that has no row once the creation locks show it is still missing.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @return array<string, mixed>
     */
    private function retargetMissing(array $key, int $expectedRevision): array
    {
        $exists = $this->lockCreationScope($key);
        if (in_array(false, $exists, true)) {
            return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
        }
        $appeared = $this->lockStoredRow($key);
        if ($appeared !== false) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $this->view($key, $appeared), 'exists' => $exists];
        }
        $defaults = $this->defaultView($key);
        if ($expectedRevision !== 0) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $defaults, 'exists' => $exists];
        }

        return ['outcome' => self::REJECTED, 'reason' => 'not_stored', 'config' => $defaults, 'exists' => $exists];
    }

    /**
     * Applies an edit to a stored row that is locked; its characters and playthrough are only reported, never locked.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @param array<string, mixed> $current
     * @param array<string, mixed> $values
     * @return array<string, mixed>
     */
    private function editStored(array $key, array $current, array $values, int $expectedRevision): array
    {
        $exists = $this->existence($key);
        if ($current['revision'] !== $expectedRevision) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $current, 'exists' => $exists];
        }
        if ($this->sameValues($current, $values)) {
            return ['outcome' => self::ACCEPTED, 'changed' => false, 'config' => $current, 'exists' => $exists];
        }
        // The column is a BIGINT, whose largest value is PHP_INT_MAX; refuse instead of failing in SQL.
        if ($current['revision'] === PHP_INT_MAX) {
            return ['outcome' => self::REJECTED, 'reason' => 'revision_exhausted', 'config' => $current, 'exists' => $exists];
        }

        $revision = $current['revision'] + 1;
        $affinityRevision = $values['baseline_affinity'] === $current['baseline_affinity']
            ? $current['affinity_baseline_revision']
            : $revision;
        $typeRevision = $values['baseline_type'] === $current['baseline_type'] ? $current['type_baseline_revision'] : $revision;
        $signalSql = '';
        $parameters = $key + $values + ['revision' => $revision, 'affinity_revision' => $affinityRevision, 'type_revision' => $typeRevision];
        if (array_key_exists('signals', $values)) {
            $signalSql = ', signals = CAST(:signals AS jsonb)';
            $parameters['signals'] = $this->encodeSignals($values['signals']);
        }
        $row = $this->connection()->fetchAssociative(
            'UPDATE core_relationship_config SET relation_detail = :relation_detail, custom_info = :custom_info, '
            . 'private_notes = :private_notes, automatic_updates_locked = :automatic_updates_locked, '
            . 'baseline_affinity = :baseline_affinity, baseline_type = :baseline_type, revision = :revision, '
            . 'affinity_baseline_revision = :affinity_revision, type_baseline_revision = :type_revision, '
            . 'removed_at_revision = NULL, updated_at = NOW()' . $signalSql . ' '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND target_character_id = :target '
            . 'RETURNING ' . $this->storedColumns(),
            $parameters,
            $this->writeTypes()
        );
        $saved = $this->view($key, $row);
        $this->recordVisibleEdit($key, $current, $saved);

        return ['outcome' => self::ACCEPTED, 'changed' => true, 'config' => $saved, 'exists' => $exists];
    }

    /**
     * Resets a locked stored row to a tombstone at the next revision.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @param array<string, mixed> $current
     * @return array<string, mixed>
     */
    private function removeStored(array $key, array $current, int $expectedRevision): array
    {
        $exists = $this->existence($key);
        if ($current['revision'] !== $expectedRevision) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $current, 'exists' => $exists];
        }
        if ($current['removed'] === true) {
            return ['outcome' => self::ACCEPTED, 'changed' => false, 'config' => $current, 'exists' => $exists];
        }
        if ($current['revision'] === PHP_INT_MAX) {
            return ['outcome' => self::REJECTED, 'reason' => 'revision_exhausted', 'config' => $current, 'exists' => $exists];
        }

        // Both markers take the new revision even when the values were already the defaults, so an older override cannot match.
        $revision = $current['revision'] + 1;
        $row = $this->connection()->fetchAssociative(
            'UPDATE core_relationship_config SET relation_detail = \'\', custom_info = \'\', private_notes = \'\', '
            . 'automatic_updates_locked = false, baseline_affinity = 0, baseline_type = \'neutral\', '
            . 'revision = :revision, affinity_baseline_revision = :revision, type_baseline_revision = :revision, '
            . 'removed_at_revision = :revision, signals = CAST(:signals AS jsonb), updated_at = NOW() '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND target_character_id = :target '
            . 'AND revision = :expected AND removed_at_revision IS NULL '
            . 'RETURNING ' . $this->storedColumns(),
            $key + ['revision' => $revision, 'expected' => $expectedRevision, 'signals' => self::EMPTY_SIGNALS_JSON],
            ['source' => ParameterType::INTEGER, 'target' => ParameterType::INTEGER, 'revision' => ParameterType::INTEGER, 'expected' => ParameterType::INTEGER]
        );
        if ($row === false) {
            throw new RuntimeException('A locked relationship row could not be removed.');
        }
        $this->recordAuthored($key, 'remove', $current['baseline_affinity'], null, $current['baseline_type'], null);

        return ['outcome' => self::ACCEPTED, 'changed' => true, 'config' => $this->view($key, $row), 'exists' => $exists];
    }

    /**
     * Creates the row of a pair never configured, after locking its playthrough and characters so they stay while it is written.
     *
     * The characters are locked in ascending ID order with NOWAIT; one that
     * is held raises lock_not_available, which update() answers as busy.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @param array<string, mixed> $values
     * @return array<string, mixed>
     */
    private function createMissing(array $key, array $values, int $expectedRevision): array
    {
        $exists = $this->lockCreationScope($key);
        if (in_array(false, $exists, true)) {
            return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
        }

        $defaults = $this->defaultView($key);
        if ($expectedRevision !== 0) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $defaults, 'exists' => $exists];
        }
        if ($this->sameValues($defaults, $values)) {
            return ['outcome' => self::ACCEPTED, 'changed' => false, 'config' => $defaults, 'exists' => $exists];
        }

        // The same scope lock a clear holds before it scans, so this insert cannot land in the middle of that scan.
        $this->lockOutgoingScope($key['playthrough'], $key['source']);
        // A baseline marker records revision 1 only when the first values move that baseline away from its default.
        $signals = $values['signals'] ?? self::EMPTY_SIGNALS;
        $parameters = $values;
        $parameters['signals'] = $this->encodeSignals($signals);
        $row = $this->connection()->fetchAssociative(
            'INSERT INTO core_relationship_config (playthrough_id, source_character_id, target_character_id, relation_detail, '
            . 'custom_info, private_notes, automatic_updates_locked, baseline_affinity, baseline_type, revision, '
            . 'affinity_baseline_revision, type_baseline_revision, signals, created_at, updated_at) '
            . 'VALUES (:playthrough, :source, :target, :relation_detail, :custom_info, :private_notes, :automatic_updates_locked, '
            . ':baseline_affinity, :baseline_type, :revision, :affinity_revision, :type_revision, CAST(:signals AS jsonb), NOW(), NOW()) '
            . 'ON CONFLICT (playthrough_id, source_character_id, target_character_id) DO NOTHING '
            . 'RETURNING ' . $this->storedColumns(),
            $key + $parameters + [
                'revision' => 1,
                'affinity_revision' => $values['baseline_affinity'] === self::DEFAULT_AFFINITY ? 0 : 1,
                'type_revision' => $values['baseline_type'] === self::DEFAULT_TYPE ? 0 : 1,
            ],
            $this->writeTypes()
        );
        if ($row !== false) {
            $saved = $this->view($key, $row);
            $this->recordAuthored($key, 'add', null, $saved['baseline_affinity'], null, $saved['baseline_type']);

            return ['outcome' => self::ACCEPTED, 'changed' => true, 'config' => $saved, 'exists' => $exists];
        }

        // Another edit created the row first and has committed; this one was based on revision 0.
        $winner = $this->lockStoredRow($key);
        if ($winner === false) {
            throw new RuntimeException('A relationship configuration row reported as conflicting could not be read.');
        }

        return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $this->view($key, $winner), 'exists' => $exists];
    }

    /**
     * Answers a removal of a pair that had no row after the creation locks were taken.
     *
     * The row is locked again after those locks. One that appeared is a stale
     * revision, not a tombstone written over it. A pair that is still absent
     * is removed only as a no-op at revision 0: no tombstone is inserted, so
     * gameplay that already applies to the never-configured defaults stays.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @return array<string, mixed>
     */
    private function removeMissing(array $key, int $expectedRevision): array
    {
        $exists = $this->lockCreationScope($key);
        if (in_array(false, $exists, true)) {
            return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
        }
        $appeared = $this->lockStoredRow($key);
        if ($appeared !== false) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $this->view($key, $appeared), 'exists' => $exists];
        }
        $defaults = $this->defaultView($key);
        if ($expectedRevision !== 0) {
            return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'config' => $defaults, 'exists' => $exists];
        }

        return ['outcome' => self::ACCEPTED, 'changed' => false, 'config' => $defaults, 'exists' => $exists];
    }

    /**
     * Locks the playthrough and both characters in the creation order and reports which exist.
     *
     * The characters are locked in ascending ID order with NOWAIT. One that
     * is held raises lock_not_available, which the caller answers as busy.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @return array{playthrough: bool, source_character: bool, target_character: bool}
     */
    private function lockCreationScope(array $key): array
    {
        $connection = $this->connection();
        $playthroughExists = $connection->fetchOne(
            'SELECT 1 FROM core_playthrough WHERE playthrough_id = :playthrough FOR KEY SHARE',
            ['playthrough' => $key['playthrough']]
        ) !== false;
        $characters = [$key['source'], $key['target']];
        sort($characters);
        $found = [];
        foreach ($characters as $characterId) {
            $found[$characterId] = $connection->fetchOne(
                'SELECT 1 FROM core_npc WHERE character_id = :character FOR KEY SHARE NOWAIT',
                ['character' => $characterId],
                ['character' => ParameterType::INTEGER]
            ) !== false;
        }

        return [
            'playthrough' => $playthroughExists,
            'source_character' => $found[$key['source']],
            'target_character' => $found[$key['target']],
        ];
    }

    /**
     * Reads the given columns of a pair together with whether its playthrough and characters exist, in one statement.
     *
     * @param array<int, string> $columns
     * @return array<string, mixed>
     */
    private function readWith(array $columns, string $playthroughId, int $sourceCharacterId, int $targetCharacterId): array
    {
        $key = ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'target' => $targetCharacterId];
        $selected = implode(', ', array_map(static fn (string $column): string => "c.{$column}", [...$columns, 'removed_at_revision']));
        $row = $this->connection()->fetchAssociative(
            'SELECT EXISTS (SELECT 1 FROM core_playthrough p WHERE p.playthrough_id = :playthrough) AS playthrough_exists, '
            . 'EXISTS (SELECT 1 FROM core_npc s WHERE s.character_id = :source) AS source_exists, '
            . 'EXISTS (SELECT 1 FROM core_npc t WHERE t.character_id = :target) AS target_exists, '
            . "c.revision IS NOT NULL AS stored, {$selected} "
            . 'FROM (SELECT 1) one LEFT JOIN core_relationship_config c ON c.playthrough_id = :playthrough '
            . 'AND c.source_character_id = :source AND c.target_character_id = :target',
            $key,
            ['source' => ParameterType::INTEGER, 'target' => ParameterType::INTEGER]
        );
        $exists = [
            'playthrough' => (bool) $row['playthrough_exists'],
            'source_character' => (bool) $row['source_exists'],
            'target_character' => (bool) $row['target_exists'],
        ];

        if ((bool) $row['stored']) {
            $config = $this->view($key, $row);
        } elseif (!in_array(false, $exists, true)) {
            $config = $this->defaultView($key);
        } else {
            return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
        }
        if (in_array('signals', $columns, true)) {
            $config = $this->withAutomaticSignals($config);
        }

        // The default view holds every field; keep only the ones that were asked for.
        $identity = ['playthrough_id', 'source_character_id', 'target_character_id', 'stored', 'removed'];
        if (in_array('signals', $columns, true)) {
            $identity[] = 'automatic_signals';
            $identity[] = 'effective_signals';
        }
        $kept = array_flip(array_merge($identity, $columns));

        return ['outcome' => self::ACCEPTED, 'config' => array_intersect_key($config, $kept), 'exists' => $exists];
    }

    /**
     * Takes the outgoing-scope advisory lock used by a clear, an insert and the source automatic-update lock.
     *
     * Take any timeline, session and NPC endpoint locks first, then take this
     * lock before any pair-row locks. This lock does not include
     * the playthrough, the NPCs or the pair rows.
     */
    public static function serializeOutgoing(string $playthroughId, int $sourceCharacterId): void
    {
        $dao = self::getInstance();
        $dao->checkScope($playthroughId, $sourceCharacterId);
        $dao->lockOutgoingScope($playthroughId, $sourceCharacterId);
    }

    /**
     * Reads the outgoing automatic-update lock for one source NPC in one playthrough.
     *
     * No row is unlocked at revision 0 when the playthrough and the source exist.
     * A stored row is returned even when one of them is gone. Nothing is locked.
     *
     * @return array{outcome: string, reason?: string, lock?: array<string, mixed>, exists?: array{playthrough: bool, source_character: bool}}
     * @throws InvalidArgumentException When the playthrough or the source character ID is invalid.
     */
    public static function readSourceLock(mixed $playthroughId, mixed $sourceCharacterId): array
    {
        $dao = self::getInstance();
        $dao->checkScope($playthroughId, $sourceCharacterId);
        $exists = $dao->scopeExists($playthroughId, $sourceCharacterId);
        $row = $dao->connection()->fetchAssociative(
            'SELECT locked, revision FROM core_relationship_source_lock '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source',
            ['playthrough' => $playthroughId, 'source' => $sourceCharacterId],
            ['source' => ParameterType::INTEGER]
        );
        if ($row === false) {
            if (in_array(false, $exists, true)) {
                return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
            }

            return ['outcome' => self::ACCEPTED, 'lock' => $dao->sourceLockView($playthroughId, $sourceCharacterId, false, 0, false), 'exists' => $exists];
        }

        return [
            'outcome' => self::ACCEPTED,
            'lock' => $dao->sourceLockView($playthroughId, $sourceCharacterId, $dao->storedBoolean($row['locked']), (int) $row['revision'], true),
            'exists' => $exists,
        ];
    }

    /**
     * Sets the outgoing automatic-update lock when $expectedRevision is still current.
     *
     * The outgoing advisory lock is taken before the lock row. Pair rows are not
     * locked or written, and the timeline control is not locked. The same value
     * is accepted without a new revision. Unlocking advances the revision, so a
     * witness from before the lock no longer matches. A missing scope with no
     * row is not_found and creates nothing.
     *
     * @return array{outcome: string, changed?: bool, reason?: string, lock?: array<string, mixed>, exists?: array{playthrough: bool, source_character: bool}}
     * @throws InvalidArgumentException When the scope, the flag or the revision is invalid.
     */
    public static function updateSourceLock(mixed $playthroughId, mixed $sourceCharacterId, mixed $locked, mixed $expectedRevision): array
    {
        $dao = self::getInstance();
        $dao->checkScope($playthroughId, $sourceCharacterId);
        if (!is_bool($locked)) {
            throw new InvalidArgumentException('The locked field must be true or false.');
        }
        if (!is_int($expectedRevision) || $expectedRevision < 0) {
            throw new InvalidArgumentException('The expected lock revision must be a non-negative integer.');
        }

        return $dao->connection()->transactional(
            static function () use ($dao, $playthroughId, $sourceCharacterId, $locked, $expectedRevision): array {
                $exists = $dao->scopeExists($playthroughId, $sourceCharacterId);
                $dao->lockOutgoingScope($playthroughId, $sourceCharacterId);
                $row = $dao->connection()->fetchAssociative(
                    'SELECT locked, revision FROM core_relationship_source_lock '
                    . 'WHERE playthrough_id = :playthrough AND source_character_id = :source FOR NO KEY UPDATE',
                    ['playthrough' => $playthroughId, 'source' => $sourceCharacterId],
                    ['source' => ParameterType::INTEGER]
                );
                if ($row === false) {
                    if (in_array(false, $exists, true)) {
                        return ['outcome' => self::REJECTED, 'reason' => 'not_found', 'exists' => $exists];
                    }
                    $current = $dao->sourceLockView($playthroughId, $sourceCharacterId, false, 0, false);
                    if ($expectedRevision !== 0) {
                        return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'lock' => $current, 'exists' => $exists];
                    }
                    if ($locked === false) {
                        return ['outcome' => self::ACCEPTED, 'changed' => false, 'lock' => $current, 'exists' => $exists];
                    }
                    $dao->connection()->executeStatement(
                        'INSERT INTO core_relationship_source_lock (playthrough_id, source_character_id, locked, revision) '
                        . 'VALUES (:playthrough, :source, :locked, 1)',
                        ['playthrough' => $playthroughId, 'source' => $sourceCharacterId, 'locked' => true],
                        ['source' => ParameterType::INTEGER, 'locked' => ParameterType::BOOLEAN]
                    );

                    return [
                        'outcome' => self::ACCEPTED,
                        'changed' => true,
                        'lock' => $dao->sourceLockView($playthroughId, $sourceCharacterId, true, 1, true),
                        'exists' => $exists,
                    ];
                }

                $revision = (int) $row['revision'];
                $currentLocked = $dao->storedBoolean($row['locked']);
                $current = $dao->sourceLockView($playthroughId, $sourceCharacterId, $currentLocked, $revision, true);
                if ($revision !== $expectedRevision) {
                    return ['outcome' => self::REJECTED, 'reason' => 'stale_revision', 'lock' => $current, 'exists' => $exists];
                }
                if ($currentLocked === $locked) {
                    return ['outcome' => self::ACCEPTED, 'changed' => false, 'lock' => $current, 'exists' => $exists];
                }
                if ($revision === PHP_INT_MAX) {
                    return ['outcome' => self::REJECTED, 'reason' => 'revision_exhausted', 'lock' => $current, 'exists' => $exists];
                }
                $next = $revision + 1;
                $updated = $dao->connection()->fetchAssociative(
                    'UPDATE core_relationship_source_lock SET locked = :locked, revision = :revision '
                    . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND revision = :expected '
                    . 'RETURNING locked, revision',
                    [
                        'playthrough' => $playthroughId,
                        'source' => $sourceCharacterId,
                        'locked' => $locked,
                        'revision' => $next,
                        'expected' => $expectedRevision,
                    ],
                    [
                        'source' => ParameterType::INTEGER,
                        'locked' => ParameterType::BOOLEAN,
                        'revision' => ParameterType::INTEGER,
                        'expected' => ParameterType::INTEGER,
                    ]
                );
                if ($updated === false) {
                    throw new RuntimeException('A locked relationship source row could not be updated.');
                }

                return [
                    'outcome' => self::ACCEPTED,
                    'changed' => true,
                    'lock' => $dao->sourceLockView($playthroughId, $sourceCharacterId, $dao->storedBoolean($updated['locked']), (int) $updated['revision'], true),
                    'exists' => $exists,
                ];
            }
        );
    }

    /**
     * Builds the lock answer. stored is false only for the absent unlocked revision 0.
     *
     * @return array{playthrough_id: string, source_character_id: int, locked: bool, revision: int, stored: bool}
     */
    private function sourceLockView(string $playthroughId, int $sourceCharacterId, bool $locked, int $revision, bool $stored): array
    {
        return [
            'playthrough_id' => $playthroughId,
            'source_character_id' => $sourceCharacterId,
            'locked' => $locked,
            'revision' => $revision,
            'stored' => $stored,
        ];
    }

    /** Reads a PostgreSQL boolean without treating the text "f" as true. */
    private function storedBoolean(mixed $value): bool
    {
        return $value === true || $value === 1 || $value === '1' || $value === 't' || $value === 'true';
    }

    /**
     * Serializes inserts and a clear of one outgoing scope without locking the playthrough or the NPCs.
     *
     * hashtext can collide, and a collision only makes two scopes wait. The
     * row predicates stay exact. Transaction-level locks end at commit and
     * do not stack.
     */
    private function lockOutgoingScope(string $playthroughId, int $sourceCharacterId): void
    {
        $this->connection()->fetchOne(
            'SELECT pg_advisory_xact_lock(hashtext(:playthrough), :source)',
            ['playthrough' => $playthroughId, 'source' => $sourceCharacterId],
            ['source' => ParameterType::INTEGER]
        );
    }

    /**
     * Locks every stored row of one outgoing scope in primary-key order.
     *
     * Tombstones are included so a revival waits until the clear commits.
     * Incoming rows have a different source and are not selected.
     *
     * @return list<array<string, mixed>>
     */
    private function lockScopeRows(string $playthroughId, int $sourceCharacterId): array
    {
        return $this->connection()->fetchAllAssociative(
            'SELECT target_character_id, ' . $this->storedColumns() . ' FROM core_relationship_config '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source '
            . 'ORDER BY target_character_id FOR NO KEY UPDATE',
            ['playthrough' => $playthroughId, 'source' => $sourceCharacterId],
            ['source' => ParameterType::INTEGER]
        );
    }

    /**
     * Reports whether the playthrough and the source character exist, without locking either.
     *
     * @return array{playthrough: bool, source_character: bool}
     */
    private function scopeExists(string $playthroughId, int $sourceCharacterId): array
    {
        $row = $this->connection()->fetchAssociative(
            'SELECT EXISTS (SELECT 1 FROM core_playthrough WHERE playthrough_id = :playthrough) AS playthrough_exists, '
            . 'EXISTS (SELECT 1 FROM core_npc WHERE character_id = :source) AS source_exists',
            ['playthrough' => $playthroughId, 'source' => $sourceCharacterId],
            ['source' => ParameterType::INTEGER]
        );

        return [
            'playthrough' => (bool) $row['playthrough_exists'],
            'source_character' => (bool) $row['source_exists'],
        ];
    }

    /**
     * Locks the stored row of the pair against other edits and returns it, or false when there is none.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @return array<string, mixed>|false
     */
    private function lockStoredRow(array $key): array|false
    {
        return $this->connection()->fetchAssociative(
            'SELECT ' . $this->storedColumns() . ' FROM core_relationship_config '
            . 'WHERE playthrough_id = :playthrough AND source_character_id = :source AND target_character_id = :target '
            . 'FOR NO KEY UPDATE',
            $key,
            ['source' => ParameterType::INTEGER, 'target' => ParameterType::INTEGER]
        );
    }

    /**
     * Tells whether the playthrough and both characters of the pair exist now, without locking them.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @return array{playthrough: bool, source_character: bool, target_character: bool}
     */
    private function existence(array $key): array
    {
        $row = $this->connection()->fetchAssociative(
            'SELECT EXISTS (SELECT 1 FROM core_playthrough WHERE playthrough_id = :playthrough) AS playthrough_exists, '
            . 'EXISTS (SELECT 1 FROM core_npc WHERE character_id = :source) AS source_exists, '
            . 'EXISTS (SELECT 1 FROM core_npc WHERE character_id = :target) AS target_exists',
            $key,
            ['source' => ParameterType::INTEGER, 'target' => ParameterType::INTEGER]
        );

        return [
            'playthrough' => (bool) $row['playthrough_exists'],
            'source_character' => (bool) $row['source_exists'],
            'target_character' => (bool) $row['target_exists'],
        ];
    }

    /**
     * Refuses a key that is not a lowercase UUID and two different positive character IDs.
     *
     * @throws InvalidArgumentException When the key is invalid.
     */
    private function checkKey(mixed $playthroughId, mixed $sourceCharacterId, mixed $targetCharacterId): void
    {
        $this->checkScope($playthroughId, $sourceCharacterId);
        if (!is_int($targetCharacterId) || $targetCharacterId < 1 || $targetCharacterId > self::CHARACTER_ID_MAX) {
            throw new InvalidArgumentException('The target character ID must be a positive integer.');
        }
        if ($sourceCharacterId === $targetCharacterId) {
            throw new InvalidArgumentException('A relationship needs two different characters.');
        }
    }

    /**
     * Refuses a playthrough that is not a lowercase UUID or a source that is not a positive character ID.
     *
     * @throws InvalidArgumentException When the playthrough or the source character ID is invalid.
     */
    private function checkScope(mixed $playthroughId, mixed $sourceCharacterId): void
    {
        if (!is_string($playthroughId) || preg_match(self::UUID_PATTERN, $playthroughId) !== 1) {
            throw new InvalidArgumentException('The playthrough ID must be a lowercase UUID.');
        }
        if (!is_int($sourceCharacterId) || $sourceCharacterId < 1 || $sourceCharacterId > self::CHARACTER_ID_MAX) {
            throw new InvalidArgumentException('The source character ID must be a positive integer.');
        }
    }

    /**
     * Checks an authored signals object and returns it in key order.
     *
     * Texts are UTF-8, without NUL, at most SIGNAL_TEXT_MAX_LENGTH code points.
     * Deltas are integers in the affinity range, or null. No other key is kept.
     *
     * @return array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}
     * @throws InvalidArgumentException When the object is missing a key or a value does not fit.
     */
    private function checkSignals(mixed $signals): array
    {
        if (!is_array($signals) || array_is_list($signals)) {
            throw new InvalidArgumentException('signals must be an object with last, best, worst, best_delta and worst_delta.');
        }
        $unknown = array_diff(array_map('strval', array_keys($signals)), self::SIGNAL_KEYS);
        $missing = array_diff(self::SIGNAL_KEYS, array_keys($signals));
        if ($unknown !== [] || $missing !== []) {
            throw new InvalidArgumentException('signals must hold exactly last, best, worst, best_delta and worst_delta.');
        }
        $texts = [];
        foreach (['last', 'best', 'worst'] as $key) {
            $text = $signals[$key];
            if (!is_string($text) || !mb_check_encoding($text, 'UTF-8')) {
                throw new InvalidArgumentException("signals.{$key} must be valid UTF-8 text.");
            }
            if (str_contains($text, "\0")) {
                throw new InvalidArgumentException("signals.{$key} must not contain NUL characters.");
            }
            if (mb_strlen($text, 'UTF-8') > self::SIGNAL_TEXT_MAX_LENGTH) {
                throw new InvalidArgumentException('signals.' . $key . ' must be at most ' . self::SIGNAL_TEXT_MAX_LENGTH . ' characters long.');
            }
            $texts[$key] = $text;
        }
        $deltas = [];
        foreach (['best_delta', 'worst_delta'] as $key) {
            $delta = $signals[$key];
            if ($delta !== null && (!is_int($delta) || $delta < self::AFFINITY_MIN || $delta > self::AFFINITY_MAX)) {
                throw new InvalidArgumentException(
                    "signals.{$key} must be an integer from " . self::AFFINITY_MIN . ' to ' . self::AFFINITY_MAX . ', or null.'
                );
            }
            $deltas[$key] = $delta;
        }

        return [
            'last' => $texts['last'],
            'best' => $texts['best'],
            'worst' => $texts['worst'],
            'best_delta' => $deltas['best_delta'],
            'worst_delta' => $deltas['worst_delta'],
        ];
    }

    /**
     * Encodes signals for a jsonb parameter.
     *
     * @param array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null} $signals
     */
    private function encodeSignals(array $signals): string
    {
        return json_encode($signals, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
    }

    /**
     * Returns stored signals when they still match the authored object, and the empty object otherwise.
     *
     * A value that is not that object is not returned. List and pair reads use
     * this so private notes and unvalidated text cannot leave through signals.
     *
     * @return array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}
     */
    private function decodeSignals(mixed $value): array
    {
        if (is_string($value)) {
            try {
                $value = json_decode($value, true, 8, JSON_THROW_ON_ERROR);
            } catch (JsonException) {
                return self::EMPTY_SIGNALS;
            }
        }
        try {
            return $this->checkSignals($value);
        } catch (InvalidArgumentException) {
            return self::EMPTY_SIGNALS;
        }
    }

    /**
     * Checks the six authored fields exactly as given and returns them with the baseline type in its stored form.
     *
     * @return array{relation_detail: string, custom_info: string, private_notes: string, automatic_updates_locked: bool, baseline_affinity: int, baseline_type: string}
     * @throws InvalidArgumentException When a field is missing, unknown or invalid.
     */
    private function checkFields(mixed $fields): array
    {
        if (!is_array($fields)) {
            throw new InvalidArgumentException('The relationship fields must be an array of all six fields.');
        }
        $unknown = array_diff(array_map('strval', array_keys($fields)), self::FIELDS);
        if ($unknown !== []) {
            throw new InvalidArgumentException('Unknown relationship fields: ' . implode(', ', $unknown) . '.');
        }
        $missing = array_diff(self::FIELDS, array_keys($fields));
        if ($missing !== []) {
            throw new InvalidArgumentException('Missing relationship fields: ' . implode(', ', $missing) . '.');
        }

        foreach (self::TEXT_LIMITS as $field => $limit) {
            $text = $fields[$field];
            if (!is_string($text) || !mb_check_encoding($text, 'UTF-8')) {
                throw new InvalidArgumentException("The {$field} must be valid UTF-8 text.");
            }
            if (str_contains($text, "\0")) {
                throw new InvalidArgumentException("The {$field} must not contain NUL characters.");
            }
            if (mb_strlen($text, 'UTF-8') > $limit) {
                throw new InvalidArgumentException("The {$field} must be at most {$limit} characters long.");
            }
        }
        if (!is_bool($fields['automatic_updates_locked'])) {
            throw new InvalidArgumentException('The automatic_updates_locked field must be true or false.');
        }
        $affinity = $fields['baseline_affinity'];
        if (!is_int($affinity) || $affinity < self::AFFINITY_MIN || $affinity > self::AFFINITY_MAX) {
            throw new InvalidArgumentException('The baseline_affinity must be an integer from ' . self::AFFINITY_MIN . ' to ' . self::AFFINITY_MAX . '.');
        }

        return [
            'relation_detail' => $fields['relation_detail'],
            'custom_info' => $fields['custom_info'],
            'private_notes' => $fields['private_notes'],
            'automatic_updates_locked' => $fields['automatic_updates_locked'],
            'baseline_affinity' => $affinity,
            'baseline_type' => $this->storedType($fields['baseline_type']),
        ];
    }

    /**
     * Returns the stored form of a baseline type: a known type as is, an alias as its type, an author's own type as is.
     *
     * @throws InvalidArgumentException When the value is none of these.
     */
    private function storedType(mixed $type): string
    {
        if (!is_string($type)) {
            throw new InvalidArgumentException('The baseline_type must be text.');
        }
        if (in_array($type, self::TYPES, true)) {
            return $type;
        }
        if (array_key_exists($type, self::TYPE_ALIASES)) {
            return self::TYPE_ALIASES[$type];
        }
        // Known types and aliases were taken above, so a custom type can never shadow one of them.
        if (preg_match(self::CUSTOM_TYPE_PATTERN, $type) !== 1) {
            throw new InvalidArgumentException(
                'The baseline_type must be a known type, an alias of one, or 1 to 50 characters of a-z, 0-9, _ and - starting with a letter.'
            );
        }

        return $type;
    }

    /**
     * Tells whether the edit would leave all six fields exactly as they are.
     *
     * @param array<string, mixed> $current
     * @param array<string, mixed> $values
     */
    private function sameValues(array $current, array $values): bool
    {
        foreach (self::FIELDS as $field) {
            if ($current[$field] !== $values[$field]) {
                return false;
            }
        }

        return !array_key_exists('signals', $values) || $current['signals'] === $values['signals'];
    }

    /**
     * Adds the settled automatic projection beside the authored object.
     *
     * A removed pair exposes neither. The authored object is not rewritten.
     * Prompt reads never ask for signals, so they do not receive either projection.
     *
     * @param array<string, mixed> $config
     * @return array<string, mixed>
     */
    private function withAutomaticSignals(array $config): array
    {
        $automatic = ($config['removed'] ?? false) === true
            ? self::EMPTY_SIGNALS
            : ((new RelationshipChangeDAO($this->connection()))->automaticSignals(
                $config['playthrough_id'],
                $config['source_character_id'],
                [$config['target_character_id']]
            )[$config['target_character_id']] ?? self::EMPTY_SIGNALS);
        $config['automatic_signals'] = $automatic;
        $config['effective_signals'] = $this->effectiveSignals($config['signals'], $automatic);

        return $config;
    }

    /**
     * Lets a non-empty authored slot replace the automatic one.
     *
     * Last is authored when its text is not empty. Best and Worst are authored when
     * their text is not empty or their delta is set. An empty authored slot shows
     * the automatic sentence.
     *
     * @param array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null} $authored
     * @param array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null} $automatic
     * @return array{last: string, best: string, worst: string, best_delta: int|null, worst_delta: int|null}
     */
    private function effectiveSignals(array $authored, array $automatic): array
    {
        $bestAuthored = $authored['best'] !== '' || $authored['best_delta'] !== null;
        $worstAuthored = $authored['worst'] !== '' || $authored['worst_delta'] !== null;

        return [
            'last' => $authored['last'] !== '' ? $authored['last'] : $automatic['last'],
            'best' => $bestAuthored ? $authored['best'] : $automatic['best'],
            'worst' => $worstAuthored ? $authored['worst'] : $automatic['worst'],
            'best_delta' => $bestAuthored ? $authored['best_delta'] : $automatic['best_delta'],
            'worst_delta' => $worstAuthored ? $authored['worst_delta'] : $automatic['worst_delta'],
        ];
    }

    /**
     * Describes a pair from the stored columns that were read; columns that were not read are left out.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @param array<string, mixed> $row
     * @return array<string, mixed>
     */
    private function view(array $key, array $row): array
    {
        $view = [
            'playthrough_id' => $key['playthrough'],
            'source_character_id' => $key['source'],
            'target_character_id' => $key['target'],
            'stored' => true,
        ];
        foreach (self::COLUMNS as $column) {
            if (!array_key_exists($column, $row)) {
                continue;
            }
            $value = $row[$column];
            $view[$column] = match ($column) {
                'signals' => $this->decodeSignals($value),
                'automatic_updates_locked' => (bool) $value,
                'baseline_affinity', 'revision', 'affinity_baseline_revision', 'type_baseline_revision' => (int) $value,
                default => (string) $value,
            };
        }
        if (array_key_exists('removed_at_revision', $row)) {
            $view['removed'] = $row['removed_at_revision'] !== null;
        }

        return $view;
    }

    /**
     * Describes a pair never configured: the defaults at revision 0, with no stored times.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @return array<string, mixed>
     */
    private function defaultView(array $key): array
    {
        return [
            'playthrough_id' => $key['playthrough'],
            'source_character_id' => $key['source'],
            'target_character_id' => $key['target'],
            'stored' => false,
            'removed' => false,
            'relation_detail' => '',
            'custom_info' => '',
            'private_notes' => '',
            'automatic_updates_locked' => false,
            'baseline_affinity' => self::DEFAULT_AFFINITY,
            'baseline_type' => self::DEFAULT_TYPE,
            'signals' => self::EMPTY_SIGNALS,
            'revision' => 0,
            'affinity_baseline_revision' => 0,
            'type_baseline_revision' => 0,
            'created_at' => null,
            'updated_at' => null,
        ];
    }

    /**
     * Records an add, or the affinity and type deltas, after a committed edit of a stored row.
     *
     * A tombstone was not in the outgoing list, so bringing it back is an add.
     * A visible row records affinity and type only when those values change.
     * Notes, signals and the lock flag alone write nothing here. Stale and
     * unchanged edits never reach this method. A manual edit that changes both
     * writes a type row and an affinity row, each carrying both pairs. An
     * automatic checkpoint that changes both stays one affinity row; settlement
     * does not split or merge these authored rows.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     * @param array<string, mixed> $before
     * @param array<string, mixed> $after
     */
    private function recordVisibleEdit(array $key, array $before, array $after): void
    {
        if (($before['removed'] ?? false) === true) {
            $this->recordAuthored($key, 'add', null, $after['baseline_affinity'], null, $after['baseline_type']);

            return;
        }
        if ($before['baseline_affinity'] !== $after['baseline_affinity']) {
            $this->recordAuthored(
                $key,
                'affinity',
                $before['baseline_affinity'],
                $after['baseline_affinity'],
                $before['baseline_type'],
                $after['baseline_type']
            );
        }
        if ($before['baseline_type'] !== $after['baseline_type']) {
            $this->recordAuthored(
                $key,
                'type',
                $before['baseline_affinity'],
                $after['baseline_affinity'],
                $before['baseline_type'],
                $after['baseline_type']
            );
        }
    }

    /**
     * Inserts one authored delta on the connection that is already inside the edit transaction.
     *
     * @param array{playthrough: string, source: int, target: int} $key
     */
    private function recordAuthored(
        array $key,
        string $kind,
        ?int $beforeAffinity,
        ?int $afterAffinity,
        ?string $beforeType,
        ?string $afterType,
    ): void {
        (new RelationshipChangeDAO($this->connection()))->record(
            $key['playthrough'],
            $key['source'],
            $key['target'],
            $kind,
            $beforeAffinity,
            $afterAffinity,
            $beforeType,
            $afterType,
            null,
            null,
            null
        );
    }

    /**
     * Returns the stored columns of a full row, including the removal revision, in select order.
     */
    private function storedColumns(): string
    {
        return implode(', ', [...self::COLUMNS, 'removed_at_revision']);
    }

    /**
     * Returns the parameter types of a write, so booleans and integers reach PostgreSQL as such.
     *
     * @return array<string, ParameterType>
     */
    private function writeTypes(): array
    {
        return [
            'source' => ParameterType::INTEGER,
            'target' => ParameterType::INTEGER,
            'automatic_updates_locked' => ParameterType::BOOLEAN,
            'baseline_affinity' => ParameterType::INTEGER,
            'revision' => ParameterType::INTEGER,
            'affinity_revision' => ParameterType::INTEGER,
            'type_revision' => ParameterType::INTEGER,
        ];
    }

    /**
     * Returns the database connection behind the shared EntityManager.
     */
    private function connection(): Connection
    {
        return $this->entityManager->getConnection();
    }

    /**
     * Returns the configured DAO.
     */
    private static function getInstance(): self
    {
        return self::$instance ?? throw new LogicException(
            'Database::boot() must be called before relationship configuration is used.'
        );
    }
}

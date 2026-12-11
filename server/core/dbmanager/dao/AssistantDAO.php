<?php

/**
 * Reads and writes the distro assistant tables (core_assistant_*) on the shared connection.
 *
 * Only AssistantStore calls this. Every list is bounded; nothing here deletes history except
 * the explicit archive flag. JSON columns are written as JSON text and decoded on read.
 */
declare(strict_types=1);

namespace Chevo\Core\DbManager\Dao;

use Doctrine\DBAL\Connection;
use Doctrine\ORM\EntityManagerInterface;
use LogicException;

final class AssistantDAO
{
    private static ?EntityManagerInterface $entityManager = null;

    /**
     * Configures the shared DAO with the application EntityManager.
     */
    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$entityManager = $entityManager;
    }

    /**
     * Creates a conversation and returns its row.
     *
     * @return array<string, mixed>
     */
    public static function createConversation(string $id, string $surface, ?string $playthroughId, string $title): array
    {
        self::connection()->insert('core_assistant_conversation', [
            'id' => $id, 'surface' => $surface, 'playthrough_id' => $playthroughId, 'title' => $title,
        ]);

        return self::conversation($id) ?? throw new LogicException('The conversation was not stored.');
    }

    /**
     * Returns one conversation row, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function conversation(string $id): ?array
    {
        $row = self::connection()->fetchAssociative('SELECT * FROM core_assistant_conversation WHERE id = :id', ['id' => $id]);

        return $row === false ? null : $row;
    }

    /**
     * Returns the newest unarchived game conversation of a playthrough, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function latestGameConversation(string $playthroughId): ?array
    {
        $row = self::connection()->fetchAssociative(
            "SELECT * FROM core_assistant_conversation WHERE surface = 'game' AND playthrough_id = :p AND archived = FALSE "
            . 'ORDER BY updated_at DESC LIMIT 1',
            ['p' => $playthroughId]
        );

        return $row === false ? null : $row;
    }

    /**
     * Lists the newest conversations of a surface.
     *
     * @return list<array<string, mixed>>
     */
    public static function conversations(string $surface, int $limit): array
    {
        return self::connection()->fetchAllAssociative(
            'SELECT id, surface, playthrough_id, title, created_at, updated_at FROM core_assistant_conversation '
            . 'WHERE surface = :s AND archived = FALSE ORDER BY updated_at DESC LIMIT ' . max(1, min(100, $limit)),
            ['s' => $surface]
        );
    }

    /**
     * Counts unarchived conversations of a surface.
     */
    public static function countConversations(string $surface): int
    {
        return (int) self::connection()->fetchOne(
            'SELECT count(*) FROM core_assistant_conversation WHERE surface = :s AND archived = FALSE',
            ['s' => $surface]
        );
    }

    /**
     * Archives the oldest conversations of a surface beyond $keep. Nothing is deleted.
     */
    public static function archiveBeyond(string $surface, int $keep): void
    {
        self::connection()->executeStatement(
            'UPDATE core_assistant_conversation SET archived = TRUE WHERE id IN ('
            . 'SELECT id FROM core_assistant_conversation WHERE surface = :s AND archived = FALSE '
            . 'ORDER BY updated_at DESC OFFSET ' . max(1, $keep) . ')',
            ['s' => $surface]
        );
    }

    /**
     * Sets a conversation's title once, when it has none, and touches it.
     */
    public static function touchConversation(string $id, ?string $title): void
    {
        self::connection()->executeStatement(
            "UPDATE core_assistant_conversation SET updated_at = now(), title = CASE WHEN title = '' AND CAST(:t AS TEXT) IS NOT NULL THEN CAST(:t AS TEXT) ELSE title END "
            . 'WHERE id = :id',
            ['id' => $id, 't' => $title]
        );
    }

    /**
     * Archives one conversation.
     */
    public static function archiveConversation(string $id): bool
    {
        return self::connection()->executeStatement(
            'UPDATE core_assistant_conversation SET archived = TRUE WHERE id = :id AND archived = FALSE',
            ['id' => $id]
        ) === 1;
    }

    /**
     * Creates a turn in state queued.
     */
    public static function createTurn(string $id, string $conversationId, string $source, ?string $operationId, ?string $sessionId): void
    {
        self::connection()->insert('core_assistant_turn', [
            'id' => $id, 'conversation_id' => $conversationId, 'source' => $source,
            'operation_id' => $operationId, 'session_id' => $sessionId, 'state' => 'queued',
        ]);
    }

    /**
     * Returns one turn row, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function turn(string $id): ?array
    {
        $row = self::connection()->fetchAssociative('SELECT * FROM core_assistant_turn WHERE id = :id', ['id' => $id]);

        return $row === false ? null : $row;
    }

    /**
     * Returns the turn of a game operation, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function turnByOperation(string $operationId): ?array
    {
        $row = self::connection()->fetchAssociative('SELECT * FROM core_assistant_turn WHERE operation_id = :o', ['o' => $operationId]);

        return $row === false ? null : $row;
    }

    /**
     * Moves a turn from one of $from to $to. Returns whether it moved.
     *
     * @param list<string> $from
     */
    public static function moveTurn(string $id, array $from, string $to, ?string $error = null): bool
    {
        $finished = in_array($to, ['completed', 'failed', 'cancelled'], true);
        $placeholders = implode(', ', array_map(static fn (int $i): string => ':f' . $i, array_keys($from)));
        $params = ['id' => $id, 'to' => $to, 'error' => $error];
        foreach ($from as $i => $state) {
            $params['f' . $i] = $state;
        }

        return self::connection()->executeStatement(
            'UPDATE core_assistant_turn SET state = :to, error = :error'
            . ($finished ? ', finished_at = now()' : '')
            . " WHERE id = :id AND state IN ({$placeholders})",
            $params
        ) === 1;
    }

    /**
     * Returns the newest queued or running turn of a conversation, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function openTurn(string $conversationId): ?array
    {
        $row = self::connection()->fetchAssociative(
            "SELECT id, state FROM core_assistant_turn WHERE conversation_id = :c AND state IN ('queued', 'running') "
            . "AND created_at > now() - interval '10 minutes' ORDER BY created_at DESC LIMIT 1",
            ['c' => $conversationId]
        );

        return $row === false ? null : $row;
    }

    /**
     * Returns whether a conversation has a queued or running turn.
     */
    public static function hasOpenTurn(string $conversationId): bool
    {
        return self::connection()->fetchOne(
            "SELECT 1 FROM core_assistant_turn WHERE conversation_id = :c AND state IN ('queued', 'running') "
            . "AND created_at > now() - interval '10 minutes' LIMIT 1",
            ['c' => $conversationId]
        ) !== false;
    }

    /**
     * Counts turns of a surface started in the last $seconds.
     */
    public static function recentTurns(string $surface, int $seconds): int
    {
        return (int) self::connection()->fetchOne(
            'SELECT count(*) FROM core_assistant_turn t JOIN core_assistant_conversation c ON c.id = t.conversation_id '
            . "WHERE c.surface = :s AND t.created_at > now() - make_interval(secs => :n)",
            ['s' => $surface, 'n' => $seconds]
        );
    }

    /**
     * Appends one message and returns its id.
     *
     * @param array<string, mixed>|null $data
     */
    public static function addMessage(string $conversationId, ?string $turnId, string $role, string $text, ?array $data): int
    {
        return (int) self::connection()->fetchOne(
            'INSERT INTO core_assistant_message (conversation_id, turn_id, role, text, data) '
            . 'VALUES (:c, :t, :r, :x, CAST(:d AS JSONB)) RETURNING id',
            [
                'c' => $conversationId, 't' => $turnId, 'r' => $role, 'x' => $text,
                'd' => $data === null ? null : json_encode($data, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_INVALID_UTF8_SUBSTITUTE),
            ]
        );
    }

    /**
     * Lists the messages of a conversation after message id $after, oldest first.
     *
     * @return list<array<string, mixed>>
     */
    public static function messages(string $conversationId, int $after, int $limit): array
    {
        $limit = max(1, min(500, $limit));
        // A first read shows the newest lines; later reads continue after the last line seen.
        $rows = $after === 0
            ? array_reverse(self::connection()->fetchAllAssociative(
                'SELECT id, turn_id, role, text, data, created_at FROM core_assistant_message '
                . 'WHERE conversation_id = :c ORDER BY id DESC LIMIT ' . $limit,
                ['c' => $conversationId]
            ))
            : self::connection()->fetchAllAssociative(
                'SELECT id, turn_id, role, text, data, created_at FROM core_assistant_message '
                . 'WHERE conversation_id = :c AND id > :a ORDER BY id ASC LIMIT ' . $limit,
                ['c' => $conversationId, 'a' => $after]
            );

        return array_map(self::decodeJsonColumns(...), $rows);
    }

    /**
     * Returns the last $limit user and assistant messages of a conversation, oldest first.
     *
     * @return list<array<string, mixed>>
     */
    public static function recentDialogue(string $conversationId, int $limit): array
    {
        $rows = self::connection()->fetchAllAssociative(
            "SELECT role, text FROM core_assistant_message WHERE conversation_id = :c AND role IN ('user', 'assistant') "
            . 'ORDER BY id DESC LIMIT ' . max(1, min(50, $limit)),
            ['c' => $conversationId]
        );

        return array_reverse($rows);
    }

    /**
     * Stores a pending proposal.
     *
     * @param array<string, mixed> $card
     * @param array<string, mixed> $plan
     */
    public static function createProposal(string $id, string $conversationId, ?string $turnId, string $kind, array $card, array $plan, string $planHash, int $ttlSeconds): void
    {
        self::connection()->executeStatement(
            'INSERT INTO core_assistant_proposal (id, conversation_id, turn_id, kind, card, plan, plan_hash, state, expires_at) '
            . "VALUES (:id, :c, :t, :k, CAST(:card AS JSONB), CAST(:plan AS JSONB), :h, 'pending', now() + make_interval(secs => :ttl))",
            [
                'id' => $id, 'c' => $conversationId, 't' => $turnId, 'k' => $kind,
                'card' => json_encode($card, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE),
                'plan' => json_encode($plan, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE),
                'h' => $planHash, 'ttl' => $ttlSeconds,
            ]
        );
    }

    /**
     * Returns one proposal with `expired` true when its time is up, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function proposal(string $id): ?array
    {
        $row = self::connection()->fetchAssociative(
            'SELECT *, (expires_at < now()) AS expired FROM core_assistant_proposal WHERE id = :id',
            ['id' => $id]
        );

        return $row === false ? null : self::decodeJsonColumns($row);
    }

    /**
     * Returns the pending proposals of a conversation (at most a few).
     *
     * @return list<array<string, mixed>>
     */
    public static function pendingProposals(string $conversationId): array
    {
        $rows = self::connection()->fetchAllAssociative(
            "SELECT *, (expires_at < now()) AS expired FROM core_assistant_proposal WHERE conversation_id = :c AND state = 'pending' "
            . 'ORDER BY created_at DESC LIMIT 5',
            ['c' => $conversationId]
        );

        return array_map(self::decodeJsonColumns(...), $rows);
    }

    /**
     * Returns the newest pending, unexpired proposal of any conversation (id, conversation, surface), or null.
     *
     * @return array<string, mixed>|null
     */
    public static function latestPending(): ?array
    {
        $row = self::connection()->fetchAssociative(
            'SELECT p.id, p.conversation_id, c.surface FROM core_assistant_proposal p '
            . 'JOIN core_assistant_conversation c ON c.id = p.conversation_id '
            . "WHERE p.state = 'pending' AND p.expires_at > now() ORDER BY p.created_at DESC LIMIT 1"
        );

        return $row === false ? null : $row;
    }

    /**
     * Marks changes left running past $minutes (their request was stopped) as failed with an unknown outcome.
     */
    public static function sweepStaleRunning(int $minutes): int
    {
        return self::connection()->executeStatement(
            "UPDATE core_assistant_proposal SET state = 'failed', "
            . "result = jsonb_build_object('message', 'The outcome is unknown: the run was interrupted. Check the service state.') "
            . "WHERE state = 'running' AND decided_at < now() - make_interval(mins => :m)",
            ['m' => $minutes]
        );
    }

    /**
     * Returns whether any proposal of any conversation is pending and unexpired.
     */
    public static function anyPending(): bool
    {
        return self::connection()->fetchOne(
            "SELECT 1 FROM core_assistant_proposal WHERE state = 'pending' AND expires_at > now() LIMIT 1"
        ) !== false;
    }

    /**
     * Counts proposals created in the last $seconds.
     */
    public static function recentProposals(int $seconds): int
    {
        return (int) self::connection()->fetchOne(
            'SELECT count(*) FROM core_assistant_proposal WHERE created_at > now() - make_interval(secs => :n)',
            ['n' => $seconds]
        );
    }

    /**
     * Moves a proposal from $from to $to under compare-and-swap; true when it moved.
     *
     * @param array<string, mixed>|null $result
     * @param array<string, mixed>|null $undo
     */
    public static function moveProposal(string $id, string $from, string $to, ?array $result = null, ?array $undo = null): bool
    {
        return self::connection()->executeStatement(
            'UPDATE core_assistant_proposal SET state = :to, decided_at = COALESCE(decided_at, now()), '
            . 'result = COALESCE(CAST(:r AS JSONB), result), undo = COALESCE(CAST(:u AS JSONB), undo) '
            . 'WHERE id = :id AND state = :from',
            [
                'id' => $id, 'from' => $from, 'to' => $to,
                'r' => $result === null ? null : json_encode($result, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE),
                'u' => $undo === null ? null : json_encode($undo, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE),
            ]
        ) === 1;
    }

    /**
     * Expires every pending proposal of a conversation (a new turn voids them).
     */
    public static function voidPending(string $conversationId): int
    {
        return self::connection()->executeStatement(
            "UPDATE core_assistant_proposal SET state = 'cancelled', decided_at = now() WHERE conversation_id = :c AND state = 'pending'",
            ['c' => $conversationId]
        );
    }

    /**
     * Appends one audit row.
     *
     * @param array{surface: string, actor: string, event: string, proposal_id?: ?string, kind?: ?string, target?: ?string, plan_hash?: ?string, outcome?: ?string, receipt?: ?string} $row
     */
    public static function audit(array $row): void
    {
        self::connection()->insert('core_assistant_audit', $row);
    }

    /**
     * Lists the newest audit rows.
     *
     * @return list<array<string, mixed>>
     */
    public static function auditRows(int $limit): array
    {
        return self::connection()->fetchAllAssociative(
            'SELECT at, surface, actor, event, kind, target, outcome FROM core_assistant_audit ORDER BY id DESC LIMIT ' . max(1, min(200, $limit))
        );
    }

    /**
     * Decodes the JSON columns of a row.
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>
     */
    private static function decodeJsonColumns(array $row): array
    {
        foreach (['data', 'card', 'plan', 'result', 'undo'] as $column) {
            if (isset($row[$column]) && is_string($row[$column])) {
                $row[$column] = json_decode($row[$column], true);
            }
        }
        if (isset($row['expired'])) {
            $row['expired'] = $row['expired'] === true || $row['expired'] === 't' || $row['expired'] === 1 || $row['expired'] === '1';
        }

        return $row;
    }

    /**
     * Returns the shared connection.
     */
    private static function connection(): Connection
    {
        if (self::$entityManager === null) {
            throw new LogicException('AssistantDAO is not configured.');
        }

        return self::$entityManager->getConnection();
    }
}

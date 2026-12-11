<?php

/**
 * Gives the distro assistant its conversations, turns, messages, proposals and audit log.
 *
 * A thin business facade over AssistantDAO, so managers never call the DAO directly. Bounds:
 * at most MAX_CONVERSATIONS unarchived conversations per surface (older ones are archived, never
 * deleted) and history reads of at most a few hundred messages.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\AssistantDAO;

final class AssistantStore
{
    public const MAX_CONVERSATIONS = 200;

    /**
     * Creates a conversation and archives the oldest ones beyond the bound.
     *
     * @return array<string, mixed>
     */
    public static function startConversation(string $surface, ?string $playthroughId): array
    {
        $row = AssistantDAO::createConversation(self::uuid(), $surface, $playthroughId, '');
        if (AssistantDAO::countConversations($surface) > self::MAX_CONVERSATIONS) {
            AssistantDAO::archiveBeyond($surface, self::MAX_CONVERSATIONS);
        }

        return $row;
    }

    /**
     * Returns a conversation, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function conversation(string $id): ?array
    {
        return AssistantDAO::conversation($id);
    }

    /**
     * Returns the playthrough's current game conversation, creating it when there is none.
     *
     * @return array<string, mixed>
     */
    public static function gameConversation(string $playthroughId): array
    {
        return AssistantDAO::latestGameConversation($playthroughId) ?? self::startConversation('game', $playthroughId);
    }

    /**
     * Lists the newest conversations of a surface.
     *
     * @return list<array<string, mixed>>
     */
    public static function conversations(string $surface, int $limit = 30): array
    {
        return AssistantDAO::conversations($surface, $limit);
    }

    /**
     * Archives a conversation; its history stays stored.
     */
    public static function archive(string $id): bool
    {
        return AssistantDAO::archiveConversation($id);
    }

    /**
     * Sets the first title and touches the conversation.
     */
    public static function touch(string $conversationId, ?string $title = null): void
    {
        AssistantDAO::touchConversation($conversationId, $title);
    }

    /**
     * Starts a queued turn and returns its id.
     */
    public static function startTurn(string $conversationId, string $source, ?string $operationId = null, ?string $sessionId = null): string
    {
        $id = self::uuid();
        AssistantDAO::createTurn($id, $conversationId, $source, $operationId, $sessionId);

        return $id;
    }

    /**
     * Returns a turn, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function turn(string $id): ?array
    {
        return AssistantDAO::turn($id);
    }

    /**
     * Returns the turn of a game operation, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function turnByOperation(string $operationId): ?array
    {
        return AssistantDAO::turnByOperation($operationId);
    }

    /**
     * Moves a turn between states under compare-and-swap.
     *
     * @param list<string> $from
     */
    public static function moveTurn(string $id, array $from, string $to, ?string $error = null): bool
    {
        return AssistantDAO::moveTurn($id, $from, $to, $error);
    }

    /**
     * Returns the conversation's newest open turn, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function openTurn(string $conversationId): ?array
    {
        return AssistantDAO::openTurn($conversationId);
    }

    /**
     * Returns the newest pending proposal of any conversation, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function latestPending(): ?array
    {
        return AssistantDAO::latestPending();
    }

    /**
     * Ends changes whose run was interrupted (a request stopped mid-run) as failed with an unknown outcome.
     */
    public static function sweepStaleRunning(): int
    {
        return AssistantDAO::sweepStaleRunning(15);
    }

    /**
     * Returns whether the conversation is busy with an earlier turn.
     */
    public static function hasOpenTurn(string $conversationId): bool
    {
        return AssistantDAO::hasOpenTurn($conversationId);
    }

    /**
     * Counts recent turns of a surface, for rate limits.
     */
    public static function recentTurns(string $surface, int $seconds): int
    {
        return AssistantDAO::recentTurns($surface, $seconds);
    }

    /**
     * Appends a message and returns its id.
     *
     * @param array<string, mixed>|null $data
     */
    public static function addMessage(string $conversationId, ?string $turnId, string $role, string $text, ?array $data = null): int
    {
        return AssistantDAO::addMessage($conversationId, $turnId, $role, mb_substr($text, 0, 16000, 'UTF-8'), $data);
    }

    /**
     * Lists messages after an id.
     *
     * @return list<array<string, mixed>>
     */
    public static function messages(string $conversationId, int $after = 0, int $limit = 300): array
    {
        return AssistantDAO::messages($conversationId, $after, $limit);
    }

    /**
     * Returns the last user and assistant lines, oldest first.
     *
     * @return list<array<string, mixed>>
     */
    public static function recentDialogue(string $conversationId, int $limit): array
    {
        return AssistantDAO::recentDialogue($conversationId, $limit);
    }

    /**
     * Stores a pending proposal and returns its id.
     *
     * @param array<string, mixed> $card
     * @param array<string, mixed> $plan
     */
    public static function propose(string $conversationId, ?string $turnId, string $kind, array $card, array $plan, int $ttlSeconds): array
    {
        $id = self::uuid();
        $hash = hash('sha256', json_encode([$id, $kind, $plan], JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE));
        AssistantDAO::createProposal($id, $conversationId, $turnId, $kind, $card, $plan, $hash, $ttlSeconds);

        return ['id' => $id, 'plan_hash' => $hash];
    }

    /**
     * Returns a proposal, or null.
     *
     * @return array<string, mixed>|null
     */
    public static function proposal(string $id): ?array
    {
        return AssistantDAO::proposal($id);
    }

    /**
     * Lists the pending proposals of a conversation.
     *
     * @return list<array<string, mixed>>
     */
    public static function pendingProposals(string $conversationId): array
    {
        return AssistantDAO::pendingProposals($conversationId);
    }

    /**
     * Returns whether any proposal waits for approval.
     */
    public static function anyPending(): bool
    {
        return AssistantDAO::anyPending();
    }

    /**
     * Counts recent proposals, for rate limits.
     */
    public static function recentProposals(int $seconds): int
    {
        return AssistantDAO::recentProposals($seconds);
    }

    /**
     * Moves a proposal under compare-and-swap.
     *
     * @param array<string, mixed>|null $result
     * @param array<string, mixed>|null $undo
     */
    public static function moveProposal(string $id, string $from, string $to, ?array $result = null, ?array $undo = null): bool
    {
        return AssistantDAO::moveProposal($id, $from, $to, $result, $undo);
    }

    /**
     * Cancels the pending proposals of a conversation.
     */
    public static function voidPending(string $conversationId): int
    {
        return AssistantDAO::voidPending($conversationId);
    }

    /**
     * Appends an audit row; values are bounded here.
     *
     * @param array<string, string|null> $row
     */
    public static function audit(string $surface, string $actor, string $event, array $row = []): void
    {
        $clip = static fn (?string $value, int $max): ?string => $value === null ? null : mb_substr($value, 0, $max, 'UTF-8');
        AssistantDAO::audit([
            'surface' => $surface,
            'actor' => $clip($actor, 80) ?: 'local',
            'event' => $clip($event, 40),
            'proposal_id' => $row['proposal_id'] ?? null,
            'kind' => $clip($row['kind'] ?? null, 40),
            'target' => $clip($row['target'] ?? null, 120),
            'plan_hash' => $row['plan_hash'] ?? null,
            'outcome' => $clip($row['outcome'] ?? null, 40),
            'receipt' => $clip($row['receipt'] ?? null, 120),
        ]);
    }

    /**
     * Lists the newest audit rows.
     *
     * @return list<array<string, mixed>>
     */
    public static function auditRows(int $limit = 50): array
    {
        return AssistantDAO::auditRows($limit);
    }

    /**
     * Returns a new random version 4 UUID.
     */
    public static function uuid(): string
    {
        $bytes = random_bytes(16);
        $bytes[6] = chr((ord($bytes[6]) & 0x0f) | 0x40);
        $bytes[8] = chr((ord($bytes[8]) & 0x3f) | 0x80);
        $hex = bin2hex($bytes);

        return sprintf('%s-%s-%s-%s-%s', substr($hex, 0, 8), substr($hex, 8, 4), substr($hex, 12, 4), substr($hex, 16, 4), substr($hex, 20));
    }
}

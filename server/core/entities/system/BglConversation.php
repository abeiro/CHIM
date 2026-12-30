<?php

/**
 * Provides application-facing operations for Background Life conversations between NPCs.
 */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\DbManager\Dao\BglDAO;
use Chim\Core\Entities\Base\AbstractBglConversation;

class BglConversation extends AbstractBglConversation
{
    /**
     * Stores one conversation and returns its ID.
     *
     * @param array{playthrough_id: string, gamets: int, character_id: int, partner_character_id: ?int, partner_name: string,
     *     partner_plugin: ?string, partner_refid: ?string, location_id: ?int, kind: string, ledger_id: ?int,
     *     lines: list<array{speaker: string, text: string}>, summary: string} $row
     */
    public static function insert(array $row): int
    {
        return BglDAO::insertConversation($row);
    }

    /**
     * Returns the game time of the newest conversation between two people, in either direction, or null.
     *
     * A person is a character ID, or else a plugin and local FormID; the partner may be either.
     */
    public static function findLastBetween(string $playthroughId, int $characterId, ?int $partnerCharacterId, ?string $partnerPlugin,
        ?string $partnerRefid): ?int
    {
        return BglDAO::findLastConversationBetween($playthroughId, $characterId, $partnerCharacterId, $partnerPlugin, $partnerRefid);
    }

    public static function countBetween(string $playthroughId, int $characterId, ?int $partnerCharacterId, ?string $partnerPlugin,
        ?string $partnerRefid, int $since): int
    {
        return BglDAO::countConversationsBetween($playthroughId, $characterId, $partnerCharacterId, $partnerPlugin, $partnerRefid, $since);
    }

    /**
     * @return array{gamets: int, summary: string}|null The last talk between two known people up to a game time.
     */
    /**
     * @see BglDAO::findConversationsSinceRun()
     *
     * @return list<array{gamets: int, character_id: int, partner_name: string, lines: list<array{speaker: string, text: string}>}>
     */
    public static function findSinceRun(string $playthroughId, int $characterId, int $floor, int $gamets, int $limit): array
    {
        return BglDAO::findConversationsSinceRun($playthroughId, $characterId, $floor, $gamets, $limit);
    }

    public static function findLastSummary(string $playthroughId, int $characterId, int $partnerId, int $gamets): ?array
    {
        return BglDAO::findLastConversationSummary($playthroughId, $characterId, $partnerId, $gamets);
    }

    /**
     * Returns the character IDs of the people an NPC has met or dealt with: seen together, talked, wrote or has a relationship with.
     *
     * @return list<int>
     */
    public static function findAcquaintances(string $playthroughId, int $characterId): array
    {
        return BglDAO::findAcquaintances($playthroughId, $characterId);
    }
}

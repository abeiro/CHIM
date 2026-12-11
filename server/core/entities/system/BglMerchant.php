<?php

/**
 * Provides application-facing operations for the Background Life merchant catalog.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\BglDAO;
use Chevo\Core\Entities\Base\AbstractBglMerchant;

class BglMerchant extends AbstractBglMerchant
{
    /**
     * Stores the merchants the game listed: reference, name, place and vendor terms. Goods and character_id already stored stay.
     *
     * @param list<array{plugin: string, refid: string, name: string, location_id: ?int, faction_name: ?string,
     *     hours: ?array{start: int, end: int}, buys_stolen: bool, buys_non_stolen: bool}> $merchants
     */
    public static function storeListed(string $playthroughId, array $merchants): int
    {
        return BglDAO::storeListedMerchants($playthroughId, $merchants);
    }

    /**
     * Stores what one merchant held when it was read: goods names, gold, vendor terms and, when known, its character_id.
     *
     * Creates the row when the merchant was not listed yet (a merchant read before the game could list them).
     *
     * @param array{plugin: string, refid: string, name: string, character_id: ?int, location_id: ?int,
     *     hours: ?array{start: int, end: int}, buys_stolen: bool, buys_non_stolen: bool, goods: list<string>, gold: int} $merchant
     */
    public static function storeRead(string $playthroughId, array $merchant, int $gamets): void
    {
        BglDAO::storeReadMerchant($playthroughId, $merchant, $gamets);
    }

    /**
     * Notes the character_id CHIM gave a merchant of the catalog.
     */
    public static function noteCharacter(string $playthroughId, string $plugin, string $refid, int $characterId): void
    {
        BglDAO::noteMerchantCharacter($playthroughId, $plugin, $refid, $characterId);
    }

    /**
     * Returns every merchant of the playthrough's catalog, by name.
     *
     * @return list<array{plugin: string, refid: string, name: string, character_id: ?int, location_id: ?int, faction_name: ?string,
     *     hours: ?array{start: int, end: int}, buys_stolen: bool, buys_non_stolen: bool, goods: ?list<string>, gold: ?int, goods_gamets: ?int}>
     */
    public static function findAll(string $playthroughId): array
    {
        return BglDAO::findMerchants($playthroughId);
    }

    /**
     * Returns how many seconds ago the game last listed the playthrough's merchants, or null when it never did.
     */
    public static function listedAgoSeconds(string $playthroughId): ?int
    {
        return BglDAO::merchantsListedAgoSeconds($playthroughId);
    }
}

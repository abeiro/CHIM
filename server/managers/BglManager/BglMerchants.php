<?php

/**
 * Keeps the catalog of merchants Background Life NPCs know of, so they can travel to one and trade with it.
 *
 * The game lists the merchants of the loaded world with bgl.merchant.list
 * (reference, name, editor location, vendor hours and what kind of goods they
 * buy, in pages); refresh() stores the living, enabled ones in core_bgl_merchant at most every
 * RELIST_SECONDS. Each bgl.merchant.get read adds what that merchant held then
 * (remember()), so a prompt can say who sells iron ingots in another city. A
 * game that does not know bgl.merchant.list leaves the catalog to the reads.
 *
 * here() names the merchants at the NPC's place, which the worker then reads
 * like the people around it; elsewhere() lists merchants in other places for
 * the prompt, and their places become travel destinations. Both put first the
 * merchants the NPC's plans name (open orders, the thought planted from the
 * UI, recent thoughts), then those whose goods or vendor match them; the rest
 * of elsewhere() goes by distance.
 */
declare(strict_types=1);

namespace Chim\Managers\BglManager;

use Chim\Core\Entities\System\BglMerchant;
use Chim\Core\Entities\System\Location;
use Chim\Core\Entities\System\NpcActor;
use Chim\Lib\Logger;
use Chim\Managers\GameRpc\GameRpcClient;
use Chim\Managers\GameRpc\GameRpcException;
use Closure;

final class BglMerchants
{
    public const LIST_METHOD = 'bgl.merchant.list';
    // The most merchants the game is asked to list.
    public const LIST_LIMIT = 300;
    // Pages of the list read at most in one refresh.
    public const LIST_PAGES = 4;
    // Real seconds before the game is asked for the list again.
    public const RELIST_SECONDS = 6 * 3600;
    // Merchants in other places a prompt names at most.
    public const PROMPT_ELSEWHERE = 8;
    // Goods names stored for one merchant, and shown for one merchant elsewhere.
    public const STORED_GOODS = 40;
    public const SHOWN_GOODS = 5;
    private const GAME_TIMEOUT_MS = 10000;
    private const CONFIG_FILE = __DIR__ . '/../../config/config.inc.php';

    /** @var array<string, int>|null Game location ids by lower-cased plugin and upper-cased local FormID. */
    private ?array $gameLocations = null;

    /**
     * Uses the given game call, registration and location rows, or else the application's.
     *
     * @param (Closure(string, array<string, mixed>, int): array<string, mixed>)|null $callGame
     * @param (Closure(string, string): ?int)|null $register Registers an actor by plugin and refid and returns its character_id.
     * @param list<array<string, mixed>>|null $locations Rows of Location::allLocations().
     */
    public function __construct(
        private readonly ?Closure $callGame = null,
        private readonly ?Closure $register = null,
        private readonly ?array $locations = null,
    ) {
    }

    /**
     * Asks the game for its merchants and stores them, unless it did so less than RELIST_SECONDS ago; returns how many were stored.
     *
     * Null when nothing was asked or the game could not answer. Call it with nothing locked.
     */
    public function refresh(string $playthroughId, bool $force = false): ?int
    {
        $ago = BglMerchant::listedAgoSeconds($playthroughId);
        if (!$force && $ago !== null && $ago < self::RELIST_SECONDS) {
            return null;
        }
        $merchants = [];
        $offset = 0;
        // The game answers in pages; a few pages cover every vendor of a large load order.
        for ($page = 0; $page < self::LIST_PAGES && $offset !== null; $page++) {
            try {
                $answer = $this->callGame(self::LIST_METHOD, ['limit' => self::LIST_LIMIT, 'offset' => $offset]);
            } catch (GameRpcException $exception) {
                // An older game answers unknown_method; the catalog then grows from the merchants that are read.
                Logger::log(Logger::INFO, 'BglMerchants', "The game could not list its merchants: {$exception->getMessage()}");
                if ($page === 0) {
                    return null;
                }
                break;
            }
            foreach (is_array($answer['merchants'] ?? null) ? $answer['merchants'] : [] as $entry) {
                $merchant = $this->listed($entry);
                if ($merchant !== null) {
                    $merchants[] = $merchant;
                }
            }
            $next = $answer['next_offset'] ?? null;
            $offset = is_int($next) && $next > $offset ? $next : null;
        }

        return $merchants === [] ? 0 : BglMerchant::storeListed($playthroughId, $merchants);
    }

    /**
     * Stores what merchants held when the worker read them, with the NPC's place for a merchant the game never listed.
     *
     * @param list<array{character_id: int, name: string, actor: array{plugin: string, refid: string}, goods: array<string, mixed>,
     *     hours?: ?array{start: int, end: int}, buys_stolen?: bool, buys_non_stolen?: bool}> $read
     */
    public static function remember(string $playthroughId, array $read, ?int $locationId, int $gamets): void
    {
        foreach ($read as $merchant) {
            $items = array_values(array_filter($merchant['goods']['items'], static fn (array $item): bool => $item['value'] > 0 && !$item['equipped']));
            usort($items, static fn (array $a, array $b): int => [$b['value'], $a['name']] <=> [$a['value'], $b['name']]);
            BglMerchant::storeRead($playthroughId, [
                'plugin' => strtolower($merchant['actor']['plugin']),
                'refid' => strtoupper($merchant['actor']['refid']),
                'name' => $merchant['name'],
                'character_id' => $merchant['character_id'],
                'location_id' => $locationId,
                'hours' => $merchant['hours'] ?? null,
                'buys_stolen' => $merchant['buys_stolen'] ?? false,
                'buys_non_stolen' => $merchant['buys_non_stolen'] ?? true,
                'goods' => array_slice(array_values(array_unique(array_column($items, 'name'))), 0, self::STORED_GOODS),
                'gold' => (int) $merchant['goods']['gold'],
            ], $gamets);
        }
    }

    /**
     * Returns the merchants of the catalog at the NPC's place, each with a character_id; one CHIM cannot name yet is left out.
     *
     * The merchant the NPC stays beside (or came to find) comes first, then the one whose own shop it is in, then the ones its plans name (orders, the thought planted from the UI,
     * recent thoughts), then those whose goods or vendor share words with them, then the rest by name. A merchant CHIM
     * does not know is registered first (bgl.npc.register); at most $limit are returned.
     *
     * @param list<int> $skip Character ids already chosen.
     * @param list<string> $texts The NPC's plans.
     * @return list<array{character_id: int, name: string}>
     */
    public function here(string $playthroughId, ?int $locationId, BglDrive $drive, array $skip, int $limit, array $texts = [],
        ?string $beside = null): array
    {
        $ranked = [];
        foreach (BglMerchant::findAll($playthroughId) as $merchant) {
            if ($drive->isHere($locationId, $merchant['location_id'])) {
                $first = $beside !== null && mb_strtolower($merchant['name']) === mb_strtolower($beside) ? 0 : 1;
                // Standing in a merchant's own shop puts that merchant before the others of the town.
                $shop = $locationId !== null && $merchant['location_id'] === $locationId ? 0 : 1;
                $ranked[] = [[$first, $shop, ...self::relevance($merchant, $texts), $merchant['name']], $merchant];
            }
        }
        usort($ranked, static fn (array $a, array $b): int => $a[0] <=> $b[0]);
        $here = [];
        // A registration can wait seconds, so only the first few candidates are tried.
        $tries = 0;
        foreach (array_column($ranked, 1) as $merchant) {
            if (count($here) >= $limit || $tries >= $limit + 1) {
                break;
            }
            $tries++;
            if ($merchant['character_id'] !== null && in_array($merchant['character_id'], $skip, true)) {
                continue;
            }
            $characterId = $merchant['character_id'] ?? $this->characterOf($playthroughId, $merchant);
            if ($characterId !== null && !in_array($characterId, $skip, true)) {
                $here[] = ['character_id' => $characterId, 'name' => $merchant['name']];
                $skip[] = $characterId;
            }
        }

        return $here;
    }

    /**
     * Returns the names of the catalog merchants at the NPC's place other than the given ones, by name, at most PROMPT_ELSEWHERE.
     *
     * @param list<string> $read Names of the merchants whose goods the run read.
     * @return list<string>
     */
    public function othersHere(string $playthroughId, ?int $locationId, BglDrive $drive, array $read): array
    {
        $read = array_map('mb_strtolower', $read);
        $names = [];
        foreach (BglMerchant::findAll($playthroughId) as $merchant) {
            if ($drive->isHere($locationId, $merchant['location_id']) && !in_array(mb_strtolower($merchant['name']), $read, true)) {
                $names[$merchant['name']] = true;
            }
        }

        return array_slice(array_keys($names), 0, self::PROMPT_ELSEWHERE);
    }

    /**
     * Lists merchants of the catalog in other places, for the prompt and the travel destinations.
     *
     * Merchants the NPC's plans name come first, then those whose goods or vendor name share the most words with them,
     * then the nearest. At most PROMPT_ELSEWHERE.
     *
     * @param list<string> $texts The NPC's plans: open orders, the thought planted from the UI, recent thoughts.
     * @return list<array{name: string, place: string, location_id: int, vendor: ?string, goods: list<string>, hours: ?array{start: int, end: int}}>
     */
    public function elsewhere(string $playthroughId, ?int $locationId, BglDrive $drive, array $texts): array
    {
        $ranked = [];
        foreach (BglMerchant::findAll($playthroughId) as $merchant) {
            if ($merchant['location_id'] === null || $drive->isHere($locationId, $merchant['location_id'])) {
                continue;
            }
            $place = $drive->placeName($merchant['location_id']);
            if ($place === null) {
                continue;
            }
            $ranked[] = [[...self::relevance($merchant, $texts), $drive->distance($locationId, $merchant['location_id']) ?? INF, $merchant['name']], [
                'name' => $merchant['name'], 'place' => $place, 'location_id' => $merchant['location_id'],
                'detail' => $drive->placeDetail($locationId, $merchant['location_id']),
                'vendor' => $merchant['faction_name'], 'goods' => array_slice($merchant['goods'] ?? [], 0, self::SHOWN_GOODS),
                'hours' => $merchant['hours'],
            ]];
        }
        usort($ranked, static fn (array $a, array $b): int => $a[0] <=> $b[0]);

        return array_slice(array_column($ranked, 1), 0, self::PROMPT_ELSEWHERE);
    }

    /**
     * Ranks a merchant against the NPC's plans: [0 when they name it, else 1; minus the words its goods or vendor share].
     *
     * @param array{name: string, goods: ?list<string>, faction_name: ?string} $merchant
     * @param list<string> $texts
     * @return array{0: int, 1: int}
     */
    private static function relevance(array $merchant, array $texts): array
    {
        $text = mb_strtolower(implode("\n", $texts));
        $name = mb_strtolower($merchant['name']);
        $named = $text !== '' && mb_strlen($name) >= 3 && str_contains($text, $name) ? 0 : 1;
        $words = array_filter(preg_split('/[^\p{L}]+/u', $text, -1, PREG_SPLIT_NO_EMPTY) ?: [], static fn (string $word): bool => mb_strlen($word) >= 4);
        $haystack = mb_strtolower(implode(' ', [...($merchant['goods'] ?? []), (string) $merchant['faction_name']]));
        $matches = 0;
        foreach (array_unique($words) as $word) {
            // A plural in the plan ("ingots") still matches the singular name ("Iron Ingot").
            $matches += $haystack !== '' && str_contains($haystack, rtrim($word, 's')) ? 1 : 0;
        }

        return [$named, -$matches];
    }

    /**
     * Writes one merchant elsewhere as a prompt line: name, place, what it sells and its hours.
     *
     * @param array{name: string, place: string, detail?: ?string, vendor: ?string, goods: list<string>, hours: ?array{start: int, end: int}} $merchant
     */
    public static function line(array $merchant): string
    {
        $sells = $merchant['goods'] === [] ? '' : ', sells ' . implode(', ', $merchant['goods']);
        $hours = $merchant['hours'] === null || $merchant['hours']['start'] % 24 === $merchant['hours']['end'] % 24 ? ''
            : sprintf(', open %d:00 to %d:00', $merchant['hours']['start'], $merchant['hours']['end']);

        $where = ($merchant['detail'] ?? null) === null ? '' : " ({$merchant['detail']})";

        return "- {$merchant['name']} at {$merchant['place']}{$where}{$sells}{$hours}";
    }

    /**
     * Turns one bgl.merchant.list entry into a catalog row, or null when it names no actor or the merchant is dead or disabled.
     *
     * @return array{plugin: string, refid: string, name: string, location_id: ?int, faction_name: ?string,
     *     hours: ?array{start: int, end: int}, buys_stolen: bool, buys_non_stolen: bool}|null
     */
    private function listed(mixed $entry): ?array
    {
        if (!is_array($entry) || !is_array($entry['actor'] ?? null) || !is_string($entry['name'] ?? null) || trim($entry['name']) === ''
            || ($entry['dead'] ?? false) === true || ($entry['disabled'] ?? false) === true) {
            return null;
        }
        $actor = $entry['actor'];
        [$plugin, $refid] = is_string($actor['plugin'] ?? null) && is_string($actor['refid'] ?? null)
            // CHIM keeps plugin names lower-cased (core_npc_actor); the game sends them as the load order spells them.
            ? [strtolower($actor['plugin']), strtoupper($actor['refid'])]
            : (is_string($actor['rid'] ?? null) ? ['', strtoupper($actor['rid'])] : [null, null]);
        if ($plugin === null || $refid === '') {
            return null;
        }
        $location = is_array($entry['location'] ?? null) ? $entry['location'] : [];
        $locationId = is_string($location['plugin'] ?? null) && is_string($location['baseid'] ?? null)
            ? ($this->gameLocations()[strtolower($location['plugin']) . '|' . strtoupper($location['baseid'])] ?? null) : null;
        $faction = is_array($entry['faction'] ?? null) && is_string($entry['faction']['name'] ?? null) && trim($entry['faction']['name']) !== ''
            ? mb_substr(trim($entry['faction']['name']), 0, 120) : null;

        return [
            'plugin' => $plugin, 'refid' => $refid, 'name' => mb_substr(trim($entry['name']), 0, 120),
            'location_id' => $locationId, 'faction_name' => $faction,
        ] + BglEconomy::vendorTerms($entry);
    }

    /**
     * Returns the character_id of a catalog merchant, registering it with CHIM when needed; null when that did not finish.
     *
     * @param array{plugin: string, refid: string} $merchant
     */
    private function characterOf(string $playthroughId, array $merchant): ?int
    {
        $characterId = NpcActor::find(strtolower($merchant['plugin']), strtoupper($merchant['refid']))?->getCharacterId();
        if ($characterId === null && $merchant['plugin'] !== '') {
            try {
                $characterId = $this->register !== null
                    ? ($this->register)($merchant['plugin'], $merchant['refid'])
                    : (new BglConversation())->register(['plugin' => $merchant['plugin'], 'refid' => $merchant['refid']]);
            } catch (GameRpcException $exception) {
                Logger::log(Logger::DEBUG, 'BglMerchants', "{$merchant['refid']} could not be registered: {$exception->getMessage()}");

                return null;
            }
        }
        if ($characterId !== null) {
            BglMerchant::noteCharacter($playthroughId, $merchant['plugin'], $merchant['refid'], $characterId);
        }

        return $characterId;
    }

    /**
     * Returns the game locations of the catalog by plugin and local FormID.
     *
     * @return array<string, int>
     */
    private function gameLocations(): array
    {
        if ($this->gameLocations === null) {
            $this->gameLocations = [];
            foreach ($this->locations ?? Location::allLocations() as $row) {
                if (($row['kind'] ?? null) === 'game' && is_string($row['plugin'] ?? null) && is_string($row['baseid'] ?? null)) {
                    $this->gameLocations[strtolower($row['plugin']) . '|' . strtoupper($row['baseid'])] = (int) $row['location_id'];
                }
            }
        }

        return $this->gameLocations;
    }

    /**
     * Calls the game through the injected call, or through notify-server.
     *
     * @param array<string, mixed> $params
     * @return array<string, mixed>
     */
    private function callGame(string $method, array $params): array
    {
        if ($this->callGame !== null) {
            return ($this->callGame)($method, $params, self::GAME_TIMEOUT_MS);
        }

        return GameRpcClient::fromConfig(require self::CONFIG_FILE)->call($method, $params, self::GAME_TIMEOUT_MS);
    }
}

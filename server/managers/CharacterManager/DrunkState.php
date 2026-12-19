<?php

/**
 * Tells whether an NPC is drunk at a game moment, read from the drinks the game reported for it.
 *
 * The game reports every drink an NPC takes through CHIM (the consume action, or a drink the
 * player hands over) as its consume_item action. An NPC gets drunk when enough alcoholic drinks
 * fall within the drinking window, and stays drunk for the set game hours after its last drink;
 * a drink taken while drunk keeps it drunk longer. A death or a return from the dead after that
 * drink sobers it. Nothing else is stored, so a save rollback takes the state back with the events.
 *
 * A drink is alcohol when its Items page tags say so, else when it is on the shipped list below,
 * else when its name holds a word such as mead or wine. Tags written on the Items page decide
 * alone: an item tagged without "alcohol" is never alcohol.
 */
declare(strict_types=1);

namespace Chim\Managers\CharacterManager;

use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Core\DbManager\Dao\ItemDescriptionCustomDAO;
use Chim\Core\Entities\System\ItemDescription;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\ReferenceResolver\RuntimeId;
use Chim\Managers\WorldManager\WorldManager;
use InvalidArgumentException;

final class DrunkState
{
    // The Items page tag that marks a drink as alcohol.
    public const TAG = 'alcohol';
    // The newest drinks read; an NPC that drank more within a day is drunk either way.
    private const MAX_EVENTS = 40;
    // Game hours of drinks read before the window: a longer bout kept topped up still counts from its start.
    private const LOOKBACK_HOURS = 24;
    // The vanilla and DLC drinks that are alcohol, by canonical key "plugin|baseid" (the item catalog's keys).
    private const ALCOHOL = [
        'skyrim.esm|00034C5E' => 'Ale',
        'skyrim.esm|00034C5D' => 'Nord Mead',
        'skyrim.esm|0002C35A' => 'Black-Briar Mead',
        'skyrim.esm|000508CA' => 'Honningbrew Mead',
        'skyrim.esm|000555E8' => 'Dragon\'s Breath Mead',
        'skyrim.esm|00107A8A' => 'Mead with Juniper Berry',
        'skyrim.esm|0003133B' => 'Alto Wine',
        'skyrim.esm|000C5349' => 'Alto Wine',
        'skyrim.esm|0003133C' => 'Wine',
        'skyrim.esm|000C5348' => 'Wine',
        'skyrim.esm|00085368' => 'Spiced Wine',
        'skyrim.esm|0001895F' => 'Firebrand Wine',
        'skyrim.esm|000F257E' => 'Jessica\'s Wine',
        'skyrim.esm|00036D53' => 'Colovian Brandy',
        'hearthfires.esm|00003535' => 'Argonian Bloodwine',
        'hearthfires.esm|00003536' => 'Surilie Brothers Wine',
        'dragonborn.esm|000207E5' => 'Flin',
        'dragonborn.esm|000207E6' => 'Sujamma',
        'dragonborn.esm|00024E0B' => 'Sadri\'s Sujamma',
        'dragonborn.esm|000248CC' => 'Shein',
        'dragonborn.esm|000248CE' => 'Matze',
        'dragonborn.esm|000320DF' => 'Emberbrand Wine',
        'dragonborn.esm|0003572F' => 'Ashfire Mead',
        'ccbgssse001-fish.esm|00000C2D' => 'Aged Flin',
    ];
    // Whole words that mark a drink no tag and no list entry decides, such as a modded "Honey Mead".
    private const NAME_PATTERN = '/\b(ale|beer|mead|wine|bloodwine|brandy|cider|flin|matze|rum|shein|sujamma)\b/iu';

    /** @var array<string, ?float> Answers already worked out in this request, by playthrough, character and game time. */
    private static array $answers = [];

    /**
     * Returns the game hours the NPC stays drunk after $gamets, or null when it is sober or the feature is off for it.
     */
    public static function hoursLeft(string $playthroughId, int $characterId, int $gamets): ?float
    {
        $key = "{$playthroughId}|{$characterId}|{$gamets}";
        if (array_key_exists($key, self::$answers)) {
            return self::$answers[$key];
        }
        $config = new ConfigManager();
        if (!$config->isOn(ConfigManager::NPC_DRUNK_ENABLED, $characterId)) {
            return self::$answers[$key] = null;
        }
        $needed = (int) $config->getForCharacter(ConfigManager::NPC_DRUNK_DRINKS, $characterId);
        $window = (int) $config->getForCharacter(ConfigManager::NPC_DRUNK_WINDOW_HOURS, $characterId) * WorldManager::GAMETS_PER_HOUR;
        $duration = (int) $config->getForCharacter(ConfigManager::NPC_DRUNK_DURATION_HOURS, $characterId) * WorldManager::GAMETS_PER_HOUR;
        $since = $gamets - (self::LOOKBACK_HOURS * WorldManager::GAMETS_PER_HOUR) - $window;
        $drinks = array_reverse(self::alcoholicDrinks(
            ContextEventDAO::findNpcConsumeEvents($playthroughId, $characterId, $since, $gamets, self::MAX_EVENTS)
        ));

        // Oldest first: a drink that fills the window starts a bout, and every drink during a bout extends it.
        $until = null;
        $last = null;
        foreach ($drinks as $index => $drink) {
            $inWindow = count(array_filter(
                array_slice($drinks, 0, $index + 1),
                static fn (array $earlier): bool => $earlier['gamets'] >= $drink['gamets'] - $window
            ));
            if ($inWindow >= $needed || ($until !== null && $drink['gamets'] <= $until)) {
                $until = $drink['gamets'] + $duration;
                $last = $drink;
            }
        }
        if ($until === null || $last === null || $gamets > $until
            || ContextEventDAO::lifeChangeAfter($playthroughId, $characterId, $last['id'], $last['gamets'], $gamets) !== null) {
            return self::$answers[$key] = null;
        }

        return self::$answers[$key] = ($until - $gamets) / WorldManager::GAMETS_PER_HOUR;
    }

    /** Writes what a drunk NPC is told about itself. */
    public static function describe(): string
    {
        return 'You have had too much to drink and you are drunk. Talk and act like it: loose, too loud or too friendly, '
            . 'quick to overshare, losing your thread, your guard down. Slur a word now and then, but keep your words readable. '
            . 'It wears off in a few hours.';
    }

    /**
     * Keeps the drinks that are alcohol, in the order given.
     *
     * The Items page tags of all their items are read in one query.
     *
     * @param list<array{id: int, gamets: int, payload: array<string, mixed>}> $events
     * @return list<array{id: int, gamets: int, payload: array<string, mixed>}>
     */
    private static function alcoholicDrinks(array $events): array
    {
        $keys = [];
        foreach ($events as $event) {
            $key = self::itemKey($event['payload']);
            if ($key !== null) {
                $keys[$key['plugin'] . '|' . $key['baseid']] = $key;
            }
        }
        $tags = ItemDescriptionCustomDAO::findTags(array_values($keys));

        return array_values(array_filter($events, static function (array $event) use ($tags): bool {
            $key = self::itemKey($event['payload']);
            $id = $key === null ? null : $key['plugin'] . '|' . $key['baseid'];
            if ($id !== null && isset($tags[$id])) {
                return in_array(self::TAG, preg_split('/[\s,;]+/', strtolower(trim($tags[$id]))) ?: [], true);
            }
            if ($id !== null && isset(self::ALCOHOL[$id])) {
                return true;
            }
            $name = $event['payload']['item_name'] ?? null;

            return is_string($name) && preg_match(self::NAME_PATTERN, $name) === 1;
        }));
    }

    /**
     * Returns the item catalog key of a drink event's item, or null when the game sent no usable base and plugin.
     *
     * @param array<string, mixed> $payload
     * @return array{plugin: string, baseid: string}|null
     */
    private static function itemKey(array $payload): ?array
    {
        $base = RuntimeId::tryParse($payload['base_rid'] ?? null);
        if ($base === null || $base->isRuntime() || !is_string($payload['base_plugin'] ?? null)) {
            return null;
        }
        try {
            return ItemDescription::canonicalKey($payload['base_plugin'], $base->localFormId());
        } catch (InvalidArgumentException) {
            return null;
        }
    }
}

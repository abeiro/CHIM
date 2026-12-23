<?php

/**
 * Reads the sentiment relationships for the dialogue prompt and the NPC editor.
 *
 * Only NPCs with relationships.sentiments.enabled (Global, profile or NPC; off by default) get a prompt block.
 * The vector and labels come from the newest snapshot, faded to the game time of the request, so the block is
 * right even when the worker has not run for a while. Nothing here asks a model or writes.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Core\Entities\System\NpcSentiment;
use Chim\Core\Entities\System\Playthrough;
use Chim\Lib\PlayerName;
use Chim\Managers\ConfigManager\ConfigManager;

final class SentimentManager
{
    // Feelings below this are left out of the prompt.
    private const PROMPT_FEELING_FLOOR = 15;
    private const PROMPT_FEELINGS = 5;

    /**
     * Returns the player's name for a save as CHIM names the player: the configured player_name, else the character
     * name the game reported for that save. 'match' is '' when neither is known; 'display' then is "Player".
     *
     * @return array{match: string, display: string}
     */
    public static function playerNamesFor(string $playthroughId): array
    {
        $name = PlayerName::forSave(Playthrough::findCharacterName($playthroughId));

        return ['match' => $name, 'display' => $name === '' ? PlayerName::GENERIC_NAME : $name];
    }

    /**
     * Tells whether the sentiment relationships apply to an NPC, from one fresh database read (a long-running worker
     * sees a switch changed in the UI at once).
     */
    public static function enabledFor(ConfigManager $config, int $characterId): bool
    {
        return ($config->valuesForCharacterNow($characterId, ConfigManager::RELATIONSHIP_SENTIMENTS_ENABLED)[ConfigManager::RELATIONSHIP_SENTIMENTS_ENABLED] ?? false) === true;
    }

    /**
     * Returns the current feelings of an NPC toward the player, or null when it has no snapshot.
     *
     * @return array{vector: array<string, int>, labels: list<array<string, mixed>>, evaluations: int, gamets: int, updated_gamets: int}|null
     */
    public static function currentTowardPlayer(string $playthroughId, int $characterId, int $gamets): ?array
    {
        $snapshot = NpcSentiment::latestTowardPlayer($playthroughId, $characterId);
        if ($snapshot === null || !is_array($snapshot['state']['anchor'] ?? null)) {
            return null;
        }
        $at = max($gamets, (int) $snapshot['cursor_gamets']);

        return [
            'vector' => SentimentEngine::vectorAt($snapshot['state'], $at),
            'labels' => SentimentEngine::labelsAt($snapshot['state'], $at),
            'evaluations' => (int) ($snapshot['state']['interactions'] ?? 0),
            'gamets' => $at,
            'updated_gamets' => (int) $snapshot['cursor_gamets'],
        ];
    }

    /**
     * Returns the private prompt block about the NPC's feelings toward the player, or null when there is nothing
     * to say or the feature is off for this NPC.
     */
    public static function promptBlock(ConfigManager $config, string $playthroughId, int $characterId, int $gamets, string $npcName, string $playerName): ?string
    {
        if (!self::enabledFor($config, $characterId)) {
            return null;
        }
        $current = self::currentTowardPlayer($playthroughId, $characterId, $gamets);

        return $current === null ? null : self::formatPrompt($current['vector'], $current['labels'], $npcName, $playerName);
    }

    /**
     * Writes the labels and the strongest feelings as one short instruction; null when both are empty.
     *
     * @param array<string, int> $vector
     * @param list<array<string, mixed>> $labels
     */
    public static function formatPrompt(array $vector, array $labels, string $npcName, string $playerName): ?string
    {
        arsort($vector);
        $feelings = [];
        foreach ($vector as $dimension => $value) {
            if ($value >= self::PROMPT_FEELING_FLOOR && count($feelings) < self::PROMPT_FEELINGS) {
                $feelings[] = sprintf('%s %d/100', strtolower($dimension), $value);
            }
        }
        $names = array_values(array_unique(array_map(
            static fn (array $label): string => $label['displayName'] === $label['type'] ? $label['type'] : "{$label['displayName']} ({$label['type']})",
            $labels
        )));
        if ($names === [] && $feelings === []) {
            return null;
        }
        $parts = [];
        if ($names !== []) {
            $parts[] = sprintf('What %s is to %s, from their shared history: %s.', $playerName, $npcName, implode(', ', $names));
        }
        if ($feelings !== []) {
            $parts[] = sprintf('%s\'s strongest feelings toward %s: %s.', $npcName, $playerName, implode(', ', $feelings));
        }
        $parts[] = 'Let this colour the reply and the actions you choose; never name these labels or numbers.';

        return implode(' ', $parts);
    }
}

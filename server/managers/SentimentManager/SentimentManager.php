<?php

/**
 * Reads the sentiments for the dialogue prompt and the NPC editor.
 *
 * Only NPCs with sentiments.enabled (Global, profile or NPC; on by default) get a prompt block.
 * The vector and labels come from the newest snapshot, faded to the game time of the request, so the block is
 * right even when the worker has not run for a while. Nothing here asks a model or writes.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Core\DbManager\Dao\NpcSentimentDAO;
use Chim\Core\Entities\System\Npc;
use Chim\Core\Entities\System\NpcSentiment;
use Chim\Core\Entities\System\Playthrough;
use Chim\Lib\PlayerName;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\WorldManager\WorldManager;
use Chim\Workers\Sentiments\SentimentWorker;

final class SentimentManager
{
    // Other NPCs named in one prompt block of feelings between NPCs, and feelings named per NPC at most.
    public const PROMPT_NPC_TARGETS = 3;
    public const PROMPT_NPC_FEELINGS = 3;

    /**
     * Returns an NPC's canonical name, or "NPC #id" when it has none.
     */
    public static function npcName(int $characterId): string
    {
        return Npc::findByCharacterId($characterId)?->getCanonicalName() ?: "NPC #{$characterId}";
    }

    /**
     * Returns the sources of one NPC's feelings toward the player (target null) or another NPC, with the names CHIM uses.
     */
    public static function sourcesFor(string $playthroughId, int $characterId, ?int $targetId = null): SentimentSources
    {
        $npcName = self::npcName($characterId);
        $player = self::playerNamesFor($playthroughId);
        if ($targetId === null) {
            return new SentimentSources($characterId, $npcName, $player['display'], $player['match']);
        }

        return SentimentSources::forNpc($characterId, $npcName, $targetId, self::npcName($targetId), NpcSentimentDAO::findMatchNames($targetId),
            $player['display'], $player['match']);
    }

    /**
     * Tells whether an NPC -> NPC pair is learned: Learn Between NPCs on for either NPC (Sentiments does not matter).
     */
    public static function pairEnabled(ConfigManager $config, int $sourceId, int $targetId): bool
    {
        return self::npcLearningFor($config, $sourceId) || self::npcLearningFor($config, $targetId);
    }

    /**
     * Whether Learn Between NPCs (sentiments.npc_learning) is on for one NPC: its own choice, else its profile's, NPC
     * defaults, then Global. A pair learns when it is on for either NPC (pairEnabled()).
     */
    public static function npcLearningFor(ConfigManager $config, int $characterId): bool
    {
        return ($config->valuesForCharacterNow($characterId, ConfigManager::SENTIMENTS_NPC_LEARNING)[ConfigManager::SENTIMENTS_NPC_LEARNING] ?? false) === true;
    }

    /**
     * Returns the current feelings of an NPC toward another NPC, or null when the pair has no row. A learned pair
     * (state.learned) is faded to $gamets with its fade; a seed-only row keeps its seeded vector and labels.
     *
     * @return array{vector: array<string, int>, labels: list<array<string, mixed>>, evaluations: int, learned: bool, seeded: bool,
     *     relation: string|null, gamets: int, updated_gamets: int, fade: array<string, mixed>|null}|null
     */
    public static function currentTowardNpc(string $playthroughId, int $sourceId, int $targetId, int $gamets, ?SentimentParameters $parameters = null): ?array
    {
        $row = NpcSentimentDAO::latest($playthroughId, $sourceId, $targetId);

        return $row === null ? null : self::currentOfNpcRow($row, $gamets, $parameters, self::inverseKinship($playthroughId, $sourceId, $targetId));
    }

    /**
     * The kinship of a pair known outside its own snapshot state, seen from the source (what the target is to it): the
     * source's bio seed for the target (core_npc.sentiments, read directly, so it counts even when no seed row was
     * written: an NPC registered before its seed, or with Sentiments off), else the other direction's snapshot state or
     * bio seed, inverted, else the game's family relationship between them (SentimentGameRelationships). Null when none. Engines and readers use it when the pair's own state knows no tie.
     */
    public static function inverseKinship(string $playthroughId, int $sourceId, int $targetId): ?string
    {
        return self::seedKinship($sourceId, $targetId) ?? SentimentKinship::inverse(
            SentimentKinship::own(NpcSentimentDAO::latest($playthroughId, $targetId, $sourceId)['state'] ?? null) ?? self::seedKinship($targetId, $sourceId)
        ) ?? SentimentGameRelationships::kinship(SentimentGameRelationships::find($sourceId, $targetId));
    }

    /**
     * The kinship an NPC's bio seed gives for another NPC: its relation, else its Familial evidence (SentimentKinship::own()),
     * matching the target by canonical name without case. Null when the seed does not name it or names no tie.
     */
    public static function seedKinship(int $sourceId, int $targetId): ?string
    {
        $seed = NpcSentimentDAO::findSeed($sourceId)['seed'] ?? null;
        if (is_string($seed)) {
            $seed = json_decode($seed, true);
        }
        $targets = is_array($seed) && is_array($seed['targets'] ?? null) ? $seed['targets'] : [];
        $name = mb_strtolower(trim(self::npcName($targetId)));
        foreach ($targets as $targetName => $target) {
            if (is_array($target) && mb_strtolower(trim((string) $targetName)) === $name) {
                return SentimentKinship::own([
                    'evidence' => array_values(array_filter(is_array($target['evidence'] ?? null) ? $target['evidence'] : [], 'is_array')),
                    'seed' => ['relation' => is_string($target['relation'] ?? null) ? $target['relation'] : null],
                ]);
            }
        }

        return null;
    }

    /**
     * The current feelings of one NPC -> NPC snapshot row; see currentTowardNpc().
     *
     * @param array<string, mixed> $row
     * @return array<string, mixed>
     */
    public static function currentOfNpcRow(array $row, int $gamets, ?SentimentParameters $parameters = null, ?string $inverseKinship = null): array
    {
        $state = $row['state'];
        $kinship = SentimentKinship::own($state) ?? $inverseKinship;
        $learned = ($state['learned'] ?? false) === true && is_array($state['anchor'] ?? null);
        $at = max($gamets, (int) $row['cursor_gamets']);
        $seed = is_array($state['seed'] ?? null) ? $state['seed'] : (is_array($state['origin']['seed'] ?? null) ? $state['origin']['seed'] : null);

        return [
            'vector' => $learned ? SentimentEngine::vectorAt($state, $at, $parameters, $inverseKinship) : SentimentKinship::vector(array_map('intval', $row['vector']), $kinship),
            'labels' => $learned ? SentimentEngine::labelsAt($state, $at, 0, $parameters, $inverseKinship) : SentimentKinship::labels($row['labels'], $kinship),
            'kinship' => $kinship,
            'evaluations' => (int) ($state['interactions'] ?? 0),
            'learned' => $learned,
            'seeded' => $seed !== null,
            'relation' => is_string($seed['relation'] ?? null) ? $seed['relation'] : null,
            'gamets' => $at,
            'updated_gamets' => (int) $row['cursor_gamets'],
            'fade' => $learned ? SentimentReport::fade($state, $at, $parameters ?? new SentimentParameters(), $inverseKinship) : null,
        ];
    }

    /**
     * Returns the private prompt block about an NPC's learned feelings toward the other NPCs of the scene, or null.
     *
     * Only with Learn Between NPCs on, for pairs the worker learned (seed-only rows are left out: the bio already
     * reaches the prompt), at most PROMPT_NPC_TARGETS NPCs in the given order (the NPC it answers first) and, per NPC,
     * the labels and at most min(prompt_feelings, PROMPT_NPC_FEELINGS) feelings of at least prompt_min_feeling.
     *
     * @param list<int> $targetIds
     */
    public static function npcPromptBlock(ConfigManager $config, string $playthroughId, int $characterId, int $gamets, string $npcName, array $targetIds): ?string
    {
        if ($targetIds === []) {
            return null;
        }
        $parameters = SentimentParameters::forCharacter($config, $characterId);
        $lines = [];
        foreach (array_values(array_unique($targetIds)) as $targetId) {
            if (count($lines) >= self::PROMPT_NPC_TARGETS) {
                break;
            }
            if ($targetId === $characterId || !self::pairEnabled($config, $characterId, $targetId)) {
                continue;
            }
            $current = self::currentTowardNpc($playthroughId, $characterId, $targetId, $gamets, $parameters);
            if ($current === null || !$current['learned']) {
                continue;
            }
            $line = self::formatNpcLine($current['vector'], $current['labels'], self::npcName($targetId), $parameters->promptMinFeeling,
                min($parameters->promptFeelings, self::PROMPT_NPC_FEELINGS));
            if ($line !== null) {
                $lines[] = $line;
            }
        }
        if ($lines === []) {
            return null;
        }

        return sprintf('%s\'s feelings toward others here, from their shared history: %s Let this colour how %s speaks to and about them; never name these labels or numbers.',
            $npcName, implode(' ', $lines), $npcName);
    }

    /**
     * One NPC of the NPC -> NPC prompt block: "Name: labels; feelings." or null when both are empty.
     *
     * @param array<string, int> $vector
     * @param list<array<string, mixed>> $labels
     */
    public static function formatNpcLine(array $vector, array $labels, string $targetName, int $minFeeling, int $maxFeelings): ?string
    {
        arsort($vector);
        $feelings = [];
        foreach ($vector as $dimension => $value) {
            if ($value > 0 && $value >= $minFeeling && count($feelings) < $maxFeelings) {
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

        return $targetName . ': ' . implode('; ', array_filter([implode(', ', $names), implode(', ', $feelings)])) . '.';
    }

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
     * Tells whether the sentiments apply to an NPC, from one fresh database read (a long-running worker
     * sees a switch changed in the UI at once).
     */
    public static function enabledFor(ConfigManager $config, int $characterId): bool
    {
        return ($config->valuesForCharacterNow($characterId, ConfigManager::SENTIMENTS_ENABLED)[ConfigManager::SENTIMENTS_ENABLED] ?? false) === true;
    }

    /**
     * Returns the current feelings of an NPC toward the player, or null when it has no snapshot.
     *
     * @return array{vector: array<string, int>, labels: list<array<string, mixed>>, evaluations: int, gamets: int, updated_gamets: int, fade: array<string, mixed>|null}|null
     */
    public static function currentTowardPlayer(string $playthroughId, int $characterId, int $gamets, ?SentimentParameters $parameters = null): ?array
    {
        $snapshot = NpcSentiment::latestTowardPlayer($playthroughId, $characterId);
        if ($snapshot === null || !is_array($snapshot['state']['anchor'] ?? null)) {
            return null;
        }
        $at = max($gamets, (int) $snapshot['cursor_gamets']);

        return [
            'vector' => SentimentEngine::vectorAt($snapshot['state'], $at, $parameters),
            'labels' => SentimentEngine::labelsAt($snapshot['state'], $at, 0, $parameters),
            'evaluations' => (int) ($snapshot['state']['interactions'] ?? 0),
            'gamets' => $at,
            'updated_gamets' => (int) $snapshot['cursor_gamets'],
            'fade' => SentimentReport::fade($snapshot['state'], $at, $parameters ?? new SentimentParameters()),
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
        $parameters = SentimentParameters::forCharacter($config, $characterId);
        $current = self::currentTowardPlayer($playthroughId, $characterId, $gamets, $parameters);

        return $current === null ? null
            : self::formatPrompt($current['vector'], $current['labels'], $npcName, $playerName, $parameters->promptMinFeeling, $parameters->promptFeelings);
    }

    /**
     * Returns where a pair that was never evaluated starts reading, by the Global backfill setting: null for the whole
     * history (or when the save has no event that old), else the newest event at or before the start time.
     *
     * @return array{id: int, gamets: int, gametm: int}|null
     */
    public static function backfillStart(ConfigManager $config, string $playthroughId): ?array
    {
        $mode = $config->get(ConfigManager::SENTIMENTS_BACKFILL);
        if ($mode !== 'days' && $mode !== 'now') {
            return null;
        }
        $latest = ContextEventDAO::findLatestGamets($playthroughId);
        if ($latest === null) {
            return null;
        }
        if ($mode === 'now') {
            return ContextEventDAO::findLatestEventAtOrBefore($playthroughId, null);
        }
        $days = $config->get(ConfigManager::SENTIMENTS_BACKFILL_DAYS);
        $from = $latest - (int) round((is_int($days) || is_float($days) ? (float) $days : 30.0) * WorldManager::GAMETS_PER_DAY);

        return ContextEventDAO::findLatestEventAtOrBefore($playthroughId, $from);
    }

    /**
     * Writes the labels and the strongest feelings as one short instruction; null when both are empty.
     *
     * @param array<string, int> $vector
     * @param list<array<string, mixed>> $labels
     */
    public static function formatPrompt(array $vector, array $labels, string $npcName, string $playerName, int $minFeeling = 15, int $maxFeelings = 5): ?string
    {
        arsort($vector);
        $feelings = [];
        foreach ($vector as $dimension => $value) {
            if ($value > 0 && $value >= $minFeeling && count($feelings) < $maxFeelings) {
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

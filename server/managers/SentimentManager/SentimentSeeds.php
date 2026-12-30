<?php

/**
 * Starts NPC -> NPC sentiments from the NPCs' bio seeds (core_npc.sentiments), in one playthrough.
 *
 * A seed (NpcProfileValues::validateSentimentSeed()) names other NPCs, never the player, so it starts only
 * NPC -> NPC pairs; NPC -> player feelings still start empty and are learned by the worker. Each seed target whose
 * name is the canonical name of exactly one other core_npc (compared without case) becomes one snapshot row with
 * target_kind npc. The mapping is one to one:
 * - vector: the seed's 17 feelings, unchanged (0-100, multiples of 5 in the bundled bios), as the engine anchor;
 * - evidence: the seed's Context or History records, unchanged and without a game time, so they never fade;
 * - labels: SentimentClassifier on that vector and evidence, with the NPC's effective thresholds;
 * - interactions 0, so the first learned evaluation would react at full strength;
 * - the target's name, relation and a digest of the seed target are kept in state.seed.
 * The note, best and worst texts and targets that name no single known NPC stay in the seed only. A seed-only row does
 * not fade and changes only when the seed does; once the worker learns the pair (sentiments.npc_learning), it starts
 * from the seed and the seed no longer replaces it.
 *
 * A snapshot must name a cursor event, so the rows sit on the playthrough's oldest event: loading an older save keeps
 * them, and a playthrough without events gets none yet. Rows are written when an NPC is registered (npc.add), for
 * its own seed and every seed that names it, while sentiments.enabled or sentiments.npc_learning is on for the seed's
 * NPC. A seed-only row is replaced when its seed target changes and removed when the target leaves the seed. A pair
 * the worker starts learning without a seed row (NPCs registered before the switches were on) starts from its seed
 * all the same (startOf()).
 *
 * A Background Life talk between two known NPCs writes the start of the pair at once (seedPair()), in both directions:
 * the bio seed, else the game's family record (asked from the game when it is not stored yet), with the same switches.
 * Such a game-started row (state.seed.source "game") is seed-only as well: seed() never removes it for not being in the
 * bio seed, a bio seed that names the target replaces it, a changed game record refreshes it on the next talk, and the
 * worker's learning takes it over as it does a bio seed row.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Core\DbManager\Dao\NpcSentimentDAO;
use Chim\Core\Entities\System\NpcProfileValues;
use Chim\Core\Entities\System\NpcSentiment;
use Chim\Managers\ConfigManager\ConfigManager;
use InvalidArgumentException;

final class SentimentSeeds
{
    /**
     * Writes the seeded start states of an NPC's own seed and of every other seed that names it; returns the rows
     * written or removed.
     */
    public static function seedAround(ConfigManager $config, string $playthroughId, int $characterId): int
    {
        $npc = NpcSentimentDAO::findSeed($characterId);
        if ($npc === null) {
            return 0;
        }
        $changed = 0;
        foreach (array_unique([$characterId, ...NpcSentimentDAO::findSeedSourcesNaming($npc['name'])]) as $sourceId) {
            $changed += self::seed($config, $playthroughId, $sourceId);
        }

        return $changed;
    }

    /**
     * Brings one NPC's seeded NPC -> NPC rows in line with its seed; returns the rows written or removed.
     */
    public static function seed(ConfigManager $config, string $playthroughId, int $sourceId): int
    {
        // Seeds start the feelings toward other NPCs: Sentiments or Learn Between NPCs on for the seed's NPC.
        if (!SentimentManager::enabledFor($config, $sourceId) && !SentimentManager::npcLearningFor($config, $sourceId)) {
            return 0;
        }
        try {
            $seed = NpcProfileValues::validateSentimentSeed(NpcSentimentDAO::findSeed($sourceId)['seed'] ?? null);
        } catch (InvalidArgumentException) {
            // A seed the validator refuses starts nothing; the rows it started before are kept.
            return 0;
        }
        $targets = $seed['targets'] ?? [];
        $ids = NpcSentimentDAO::findCharactersNamed(array_map('strval', array_keys($targets)));
        $wanted = [];
        foreach ($targets as $name => $target) {
            $matches = $ids[mb_strtolower((string) $name)] ?? [];
            if (count($matches) === 1 && $matches[0] !== $sourceId) {
                $wanted[$matches[0]] = [(string) $name, $target];
            }
        }
        $existing = [];
        foreach (NpcSentimentDAO::latestTowardNpcs($playthroughId, $sourceId) as $row) {
            $existing[(int) $row['target_character_id']] = $row;
        }
        $changed = 0;
        foreach ($existing as $targetId => $row) {
            // Only rows the seed started go with it; a pair that learned something would be kept, and so is a start
            // from the game's family record, which no bio seed names.
            if (!isset($wanted[$targetId]) && self::seedOnly($row['state']) && ($row['state']['seed']['source'] ?? null) !== 'game') {
                $changed += NpcSentimentDAO::deleteTowardNpc($playthroughId, $sourceId, $targetId) > 0 ? 1 : 0;
            }
        }
        $anchor = $wanted === [] ? null : ContextEventDAO::findEarliestEvent($playthroughId);
        if ($anchor === null) {
            return $changed;
        }
        $parameters = SentimentParameters::forCharacter($config, $sourceId);
        foreach ($wanted as $targetId => [$name, $target]) {
            $row = $existing[$targetId] ?? null;
            $digest = hash('sha256', json_encode($target, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));
            if ($row !== null && (!self::seedOnly($row['state']) || ($row['state']['seed']['digest'] ?? null) === $digest)) {
                continue;
            }
            NpcSentiment::replace(self::snapshotOf($playthroughId, $sourceId, $targetId, $name, $target, $digest, $anchor, $parameters));
            $changed++;
        }

        return $changed;
    }

    /**
     * Writes the start of the pair in each direction whose source has Sentiments or Learn Between NPCs on and that has
     * no snapshot yet (or only a game-started seed whose record changed): startOf(), without a model call. Returns the
     * rows written. Never inside a worker capture: the game may be asked (SentimentGameRelationships::find()).
     */
    public static function seedPair(ConfigManager $config, string $playthroughId, int $firstId, int $secondId): int
    {
        if ($firstId === $secondId) {
            return 0;
        }
        $written = 0;
        foreach ([[$firstId, $secondId], [$secondId, $firstId]] as [$sourceId, $targetId]) {
            if (!SentimentManager::enabledFor($config, $sourceId) && !SentimentManager::npcLearningFor($config, $sourceId)) {
                continue;
            }
            $row = NpcSentimentDAO::latest($playthroughId, $sourceId, $targetId);
            $refresh = $row !== null && self::seedOnly($row['state']) && ($row['state']['seed']['source'] ?? null) === 'game';
            if ($row !== null && !$refresh) {
                continue;
            }
            $start = self::startOf($playthroughId, $sourceId, $targetId);
            if ($start === null || ($refresh && ($start['state']['seed']['digest'] ?? null) === ($row['state']['seed']['digest'] ?? null))) {
                continue;
            }
            $start['labels'] = SentimentParameters::forCharacter($config, $sourceId, $targetId)->classifier()->classify($start['vector'], $start['state']['evidence']);
            NpcSentiment::replace($start);
            $written++;
        }

        return $written;
    }

    /**
     * The seeded start snapshot of one pair, read without writing it, whatever the switches: from the source's bio seed
     * (when it names the target by canonical name, as seed()), else from the game's family relationship between the
     * two (SentimentGameRelationships::start(); state.seed.source "game"). Null when neither gives one or the
     * playthrough has no event.
     *
     * @return array<string, mixed>|null
     */
    public static function startOf(string $playthroughId, int $sourceId, int $targetId): ?array
    {
        return self::bioStartOf($playthroughId, $sourceId, $targetId) ?? self::gameStartOf($playthroughId, $sourceId, $targetId);
    }

    /**
     * The start snapshot the game's family relationship between two NPCs gives; see startOf().
     *
     * @return array<string, mixed>|null
     */
    public static function gameStartOf(string $playthroughId, int $sourceId, int $targetId): ?array
    {
        $start = $sourceId === $targetId ? null
            : SentimentGameRelationships::start(SentimentGameRelationships::find($sourceId, $targetId, true), SentimentManager::npcName($targetId));
        $anchor = $start === null ? null : ContextEventDAO::findEarliestEvent($playthroughId);
        if ($anchor === null) {
            return null;
        }
        $snapshot = self::snapshotOf($playthroughId, $sourceId, $targetId, $start['seed']['name'],
            ['vector' => $start['vector'], 'evidence' => $start['evidence'], 'relation' => $start['seed']['relation']], $start['seed']['digest'], $anchor, new SentimentParameters());
        $snapshot['state']['seed'] = $start['seed'];

        return $snapshot;
    }

    /**
     * @return array<string, mixed>|null
     */
    private static function bioStartOf(string $playthroughId, int $sourceId, int $targetId): ?array
    {
        try {
            $seed = NpcProfileValues::validateSentimentSeed(NpcSentimentDAO::findSeed($sourceId)['seed'] ?? null);
        } catch (InvalidArgumentException) {
            return null;
        }
        $targets = $seed['targets'] ?? [];
        $ids = NpcSentimentDAO::findCharactersNamed(array_map('strval', array_keys($targets)));
        foreach ($targets as $name => $target) {
            if (($ids[mb_strtolower((string) $name)] ?? []) === [$targetId] && $targetId !== $sourceId) {
                $anchor = ContextEventDAO::findEarliestEvent($playthroughId);
                $digest = hash('sha256', json_encode($target, JSON_THROW_ON_ERROR | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));

                return $anchor === null ? null
                    : self::snapshotOf($playthroughId, $sourceId, $targetId, (string) $name, $target, $digest, $anchor, new SentimentParameters());
            }
        }

        return null;
    }

    /**
     * Returns the start snapshot of one seed target: the engine state of a pair never evaluated, anchored on the
     * seed's vector and evidence.
     *
     * @param array<string, mixed> $target A validated seed target.
     * @param array{id: int, gamets: int, gametm: int} $anchor
     * @return array<string, mixed>
     */
    private static function snapshotOf(string $playthroughId, int $sourceId, int $targetId, string $name, array $target, string $digest, array $anchor, SentimentParameters $parameters): array
    {
        $vector = [];
        foreach (SentimentClassifier::DIMENSIONS as $dimension) {
            $vector[$dimension] = (int) $target['vector'][$dimension];
        }
        $evidence = array_values($target['evidence']);
        $state = SentimentEngine::initialState($anchor);
        $state['anchor'] = ['vector' => $vector, 'gamets' => $anchor['gamets']];
        $state['evidence'] = $evidence;
        $state['seed'] = ['name' => $name, 'relation' => is_string($target['relation'] ?? null) ? $target['relation'] : null, 'digest' => $digest];

        return [
            'playthrough_id' => $playthroughId,
            'source_character_id' => $sourceId,
            'target_character_id' => $targetId,
            'cursor_gamets' => $anchor['gamets'],
            'cursor_gametm' => $anchor['gametm'],
            'cursor_event_id' => $anchor['id'],
            'cursor_diary_id' => null,
            'state' => $state,
            'vector' => $vector,
            'labels' => $parameters->classifier()->classify($vector, $evidence),
            'evaluations' => 0,
        ];
    }

    /**
     * Tells whether a stored state is still only a seed: started from one, never evaluated and not yet taken over by the
     * worker's NPC -> NPC learning (state.learned).
     *
     * @param array<string, mixed> $state
     */
    public static function seedOnly(array $state): bool
    {
        return is_array($state['seed'] ?? null) && (int) ($state['interactions'] ?? 0) === 0 && ($state['learned'] ?? false) !== true;
    }
}

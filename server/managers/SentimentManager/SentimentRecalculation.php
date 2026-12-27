<?php

/**
 * Estimates and queues the recalculation of the sentiments of an NPC toward the player, or toward another NPC
 * (target set: an NPC -> NPC pair, learned with Learn Between NPCs).
 *
 * A recalculation replays the NPC's history, from where it starts (state "start": the backfill point, or the
 * beginning), with the NPC's current settings. The sentiments worker runs it in the background within the hourly
 * request budget (NpcSentimentRecalculationDAO); the old snapshots keep answering until it is done. Settings
 * change no request body, so a replay is answered from the reply cache except for items never asked before.
 */
declare(strict_types=1);

namespace Chim\Managers\SentimentManager;

use Chim\Core\DbManager\Dao\NpcSentimentRecalculationDAO;
use Chim\Core\Entities\System\NpcSentiment;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Workers\Sentiments\SentimentWorker;

final class SentimentRecalculation
{
    // Items read for an estimate at most; a longer history is reported as "at least".
    public const ESTIMATE_LIMIT = 20000;

    /**
     * Counts the items a recalculation would evaluate, without asking any model.
     *
     * @return array{evaluations: int, complete: bool, start_gamets: int|null}
     */
    public static function estimate(string $playthroughId, int $characterId, ?int $targetId = null): array
    {
        $state = self::startState($playthroughId, $characterId, $targetId);

        return self::countAfter($playthroughId, $characterId, $state['cursor'], $targetId) + ['start_gamets' => self::startGamets($state)];
    }

    /**
     * Counts the items that would be evaluated after a cursor (chains, reflections and combat starts), without asking any model.
     *
     * @param array<string, array{id: int, gamets: int, gametm: int}> $cursor
     * @return array{evaluations: int, complete: bool}
     */
    public static function countAfter(string $playthroughId, int $characterId, array $cursor, ?int $targetId = null): array
    {
        $sources = SentimentManager::sourcesFor($playthroughId, $characterId, $targetId);
        $count = 0;
        $read = 0;
        while (true) {
            $input = SentimentWorker::inputsAfter($playthroughId, $characterId, $cursor);
            if ($input['events'] === [] && $input['diaries'] === []) {
                return ['evaluations' => $count, 'complete' => true];
            }
            // A chain still open at the end of a batch is counted when the next batch closes it; "now" far ahead closes all.
            foreach ($sources->items($input['events'], $input['diaries'], PHP_INT_MAX) as $item) {
                if (in_array($item['kind'], ['chain', 'reflection', 'combat'], true)) {
                    $count++;
                }
            }
            foreach ($input['events'] as $event) {
                $cursor['event'] = ['id' => (int) $event['id'], 'gamets' => (int) $event['gamets'], 'gametm' => (int) $event['gametm']];
            }
            foreach ($input['diaries'] as $diary) {
                $cursor['diary'] = ['id' => (int) $diary['id'], 'gamets' => (int) $diary['gamets'], 'gametm' => (int) $diary['gametm']];
            }
            $read += count($input['events']) + count($input['diaries']);
            if ($read >= self::ESTIMATE_LIMIT) {
                return ['evaluations' => $count, 'complete' => false];
            }
        }
    }

    /**
     * Queues a recalculation (replacing a pending one) and returns its status.
     *
     * @return array<string, mixed>
     */
    public static function queue(string $playthroughId, int $characterId, ?int $targetId = null): array
    {
        $estimate = self::estimate($playthroughId, $characterId, $targetId);
        NpcSentimentRecalculationDAO::queue($playthroughId, $characterId, $targetId, self::startState($playthroughId, $characterId, $targetId),
            $estimate['evaluations'], null);

        return self::status($playthroughId, $characterId, $targetId) ?? [];
    }

    /**
     * Returns the pending recalculation of an NPC toward the player (or another NPC), or null.
     *
     * @return array{requested_at: string, evaluations: int, requests: int, estimated_evaluations: int|null}|null
     */
    public static function status(string $playthroughId, int $characterId, ?int $targetId = null): ?array
    {
        $job = NpcSentimentRecalculationDAO::find($playthroughId, $characterId, $targetId);

        return $job === null ? null : [
            'requested_at' => $job['requested_at'],
            'evaluations' => $job['evaluations'],
            'requests' => $job['requests'],
            'estimated_evaluations' => $job['estimated_evaluations'],
        ];
    }

    /**
     * The fresh state a recalculation starts from: where the NPC's current history starts (the backfill point for an NPC never evaluated);
     * for an NPC -> NPC pair, SentimentWorker::pairStartState() (from its seed or origin).
     *
     * @return array<string, mixed>
     */
    public static function startState(string $playthroughId, int $characterId, ?int $targetId = null): array
    {
        if ($targetId !== null) {
            return SentimentWorker::pairStartState(new ConfigManager(), $playthroughId, $characterId, $targetId);
        }
        $latest = NpcSentiment::latestTowardPlayer($playthroughId, $characterId);
        if ($latest === null) {
            return SentimentEngine::initialState(SentimentManager::backfillStart(new ConfigManager(), $playthroughId));
        }
        $start = $latest['state']['start'] ?? null;

        return SentimentEngine::initialState(is_array($start) ? $start : null);
    }

    /**
     * @param array<string, mixed> $state
     */
    private static function startGamets(array $state): ?int
    {
        return is_array($state['start'] ?? null) ? (int) $state['start']['gamets'] : null;
    }
}

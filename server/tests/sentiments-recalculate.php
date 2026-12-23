<?php

/**
 * Recalculates the sentiment relationships (trial) of NPCs toward the player from the start of a save, like the
 * proof of concept's tests/skyrim_dialogue_sentiment_test.php, but with CHIM's data, player name and decision model.
 *
 * Run from the server directory:
 *   php tests/sentiments-recalculate.php [--from=<NPC name|character_id>] [--to=player|<player name>] [options]
 *
 * --from          The NPC whose feelings are recalculated. Without it: every NPC that talked with the player in the save.
 * --to            Whose feelings toward: only the player for now (Phase 1); "player" or the player's name. Default player.
 * --playthrough   The save (playthrough UUID). Default: the active one.
 * --limit=N       Model evaluations per NPC; 0 for all. Default 50.
 * --enabled-only  Without --from, only NPCs with Sentiment Relationships on.
 * --dry-run       Asks no model and uses no cache: every score is neutral (2) and every choice the last one; nothing is logged.
 * --no-cache      Asks the model even when the temporary cache has the answer, and stores nothing in it.
 * --write         Replaces the stored snapshots of each pair with the recalculated one (the game then uses it).
 *                 Refused with --dry-run, and skipped for an NPC the worker is evaluating right now.
 * --html=PATH     Where to write the HTML report. Default: <system temp>/chim-sentiments/sentiment_report_from-X_to-Y.html.
 * --no-html       Writes no report.
 * --show-strength Shows the label strengths.
 *
 * It reads the real database. Without --dry-run, every answer that is not in the temporary cache is a real request
 * to the decision connector (relationships.sentiments.connector_id, else the Decisions connector), logged in
 * core_llm_request_log with its cost like any other decision. Nothing is written without --write, except the
 * request log and the cache.
 */
declare(strict_types=1);

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\Npc;
use Chim\Core\Entities\System\NpcSentiment;
use Chim\Core\Entities\System\Playthrough;
use Chim\Core\Entities\System\WorkerUnit;
use Chim\Core\DbManager\Dao\ContextEventDAO;
use Chim\Drivers\Llm\DriverSettings;
use Chim\Drivers\Llm\Drivers\DecisionModelDriver;
use Chim\Drivers\Llm\LLMWrapper;
use Chim\Managers\ConfigManager\ConfigManager;
use Chim\Managers\SentimentManager\SentimentClassifier;
use Chim\Managers\SentimentManager\SentimentEngine;
use Chim\Managers\SentimentManager\SentimentParameters;
use Chim\Managers\SentimentManager\SentimentEvaluator;
use Chim\Managers\SentimentManager\SentimentManager;
use Chim\Managers\SentimentManager\SentimentSources;
use Chim\Managers\WorldManager\WorldManager;
use Chim\Tests\Sentiments\Support\SentimentTransport;
use Chim\Workers\Sentiments\SentimentWorker;

$options = getopt('', ['from:', 'to:', 'playthrough:', 'limit:', 'enabled-only', 'dry-run', 'no-cache', 'write', 'html:', 'no-html', 'show-strength', 'help']);
if ($options === false || isset($options['help'])) {
    fwrite(STDERR, "Usage: php tests/sentiments-recalculate.php [--from=<NPC name|character_id>] [--to=player] [--playthrough=UUID]\n"
        . "  [--limit=N] [--enabled-only] [--dry-run] [--no-cache] [--write] [--html=PATH | --no-html] [--show-strength]\n");
    exit(isset($options['help']) ? 0 : 2);
}
$dryRun = isset($options['dry-run']);
$write = isset($options['write']);
$showStrength = isset($options['show-strength']);
$limit = isset($options['limit']) ? (int) $options['limit'] : 50;
if ($dryRun && $write) {
    fwrite(STDERR, "--write is refused with --dry-run: neutral answers are not feelings.\n");
    exit(2);
}

require __DIR__ . '/../vendor/autoload.php';

const SCAN = 20000;

/** In-game day and time of a gamets, for the report. */
function gameTime(int $gamets): string
{
    $day = intdiv($gamets, WorldManager::GAMETS_PER_DAY);
    $minutes = intdiv(($gamets % WorldManager::GAMETS_PER_DAY) * 1440, WorldManager::GAMETS_PER_DAY);

    return sprintf('day %d %02d:%02d', $day, intdiv($minutes, 60), $minutes % 60);
}

/** Label names, with their strengths when asked. */
function labelText(array $labels, bool $strength): string
{
    if ($labels === []) {
        return 'none';
    }

    return implode(', ', array_map(static fn (array $label): string => ($label['displayName'] ?? $label['type'])
        . ($strength && isset($label['strength']) ? ' (' . $label['strength'] . ')' : ''), $labels));
}

/** One line of text, clipped. */
function excerpt(string $text, int $length = 160): string
{
    $text = trim((string) preg_replace('/\s+/u', ' ', $text));

    return mb_strlen($text) > $length ? mb_substr($text, 0, $length - 1) . '…' : $text;
}

/** What an item is about, for the log and the report. */
function describe(array $item): string
{
    return match ($item['kind']) {
        'chain' => implode(' / ', array_map(static fn (array $line): string => $line['speaker'] . ': ' . excerpt($line['text'], 120), $item['lines'])),
        'reflection' => ($item['thought'] ? 'Thought: ' : 'Diary: ') . excerpt($item['text'], 240),
        'combat' => 'Combat start against the player (event #' . $item['id'] . ')',
        'transfer' => $item['evidence'],
        default => '',
    };
}

try {
    Database::boot();
    $config = new ConfigManager();
    $playthroughId = $options['playthrough'] ?? Playthrough::findActiveId();
    if (!is_string($playthroughId) || preg_match('/\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\z/i', $playthroughId) !== 1) {
        fwrite(STDERR, "No active save; pass --playthrough=<UUID>.\n");
        exit(1);
    }
    $names = SentimentManager::playerNamesFor($playthroughId);
    $player = $names['display'];

    $to = mb_strtolower(trim((string) ($options['to'] ?? 'player')));
    if (!in_array($to, ['player', mb_strtolower($player)], true)) {
        fwrite(STDERR, "Only feelings toward the player ({$player}) can be recalculated for now; NPC to NPC is Phase 2.\n");
        exit(2);
    }

    // The NPCs: the one asked for, else everyone who talked with the player in this save.
    if (isset($options['from'])) {
        $from = trim((string) $options['from']);
        $npc = ctype_digit($from) ? Npc::findByCharacterId((int) $from) : null;
        $matches = ctype_digit($from) ? ($npc === null ? [] : [$npc]) : Npc::findByName($from);
        if (count($matches) !== 1) {
            fwrite(STDERR, $matches === [] ? "NPC not found: {$from}\n" : "Several NPCs match; use a character ID:\n");
            foreach ($matches as $match) {
                fwrite(STDERR, "  {$match->getCharacterId()}  {$match->getCanonicalName()}\n");
            }
            exit(1);
        }
        $characterIds = [(int) $matches[0]->getCharacterId()];
    } else {
        $characterIds = array_values(array_unique([
            ...ContextEventDAO::findPlayerConversationPartners($playthroughId, SCAN),
            ...NpcSentiment::sourcesTowardPlayer($playthroughId),
        ]));
        if (isset($options['enabled-only'])) {
            $characterIds = array_values(array_filter($characterIds, static fn (int $id): bool => SentimentManager::enabledFor($config, $id)));
        }
        sort($characterIds);
    }

    // The decision model: CHIM's connector and driver, or a neutral offline stand-in for a dry run.
    if ($dryRun) {
        $driver = new DecisionModelDriver(new DriverSettings(
            driver: 'openrouterjson', url: DecisionModelDriver::DEFAULT_ENDPOINT, model: DecisionModelDriver::MODEL, apiKey: 'dry-run'
        ), new SentimentTransport());
        $model = 'dry run (neutral answers)';
    } else {
        $connectorId = SentimentWorker::connectorId($config);
        if ($connectorId === null) {
            fwrite(STDERR, "No decision connector: set Sentiment Relationships Model or the Decisions connector.\n");
            exit(1);
        }
        $driver = LLMWrapper::forDecisionConnectorId($connectorId);
        $model = "connector #{$connectorId}, " . $driver->getModel();
    }
    $evaluator = new SentimentEvaluator($driver, !$dryRun && !isset($options['no-cache']), !$dryRun);
    $connection = Database::getEntityManager()->getConnection();
    $firstLogId = (int) $connection->fetchOne('SELECT COALESCE(MAX(id), 0) FROM core_llm_request_log');

    printf("Save: %s; player: %s%s\n", $playthroughId, $player, $names['match'] === '' ? ' (name unknown: only "the player" counts as a mention)' : '');
    printf("Model: %s; cache: %s; limit: %s evaluations per NPC; write: %s\n", $model,
        $dryRun || isset($options['no-cache']) ? 'off' : 'on', $limit === 0 ? 'none' : (string) $limit, $write ? 'yes' : 'no');
    printf("NPCs: %d. Every relationship starts at 0.\n\n", count($characterIds));

    $report = [];
    foreach ($characterIds as $characterId) {
        $npcName = Npc::findByCharacterId($characterId)?->getCanonicalName() ?: "NPC #{$characterId}";
        echo "=== {$npcName} (#{$characterId}) -> {$player}" . (SentimentManager::enabledFor($config, $characterId) ? '' : ' [Sentiment Relationships off]') . " ===\n";
        $sources = new SentimentSources($characterId, $npcName, $player, $names['match']);
        $parameters = SentimentParameters::forCharacter($config, $characterId);
        $engine = new SentimentEngine($evaluator, $parameters);
        $state = SentimentEngine::initialState();
        echo 'Settings: ' . implode(', ', array_map(static fn (string $key, mixed $value): string => "{$key} {$value}", array_keys($parameters->summary()), $parameters->summary())) . "\n";
        $timeline = [];
        $stopped = false;
        while (!$stopped) {
            $input = SentimentWorker::inputsAfter($playthroughId, $characterId, $state['cursor']);
            $items = $sources->items($input['events'], $input['diaries'], time());
            if ($items === []) {
                break;
            }
            foreach ($items as $item) {
                $evaluated = in_array($item['kind'], ['chain', 'reflection', 'combat'], true);
                if ($evaluated && $limit > 0 && $engine->evaluations >= $limit) {
                    echo "(limit of {$limit} evaluations reached; use --limit=0 for all)\n";
                    $stopped = true;
                    break;
                }
                $before = SentimentEngine::vectorAt($state, $item['gamets'], $parameters);
                $labelsBefore = SentimentEngine::labelsAt($state, $item['gamets'], $item['gametm'], $parameters);
                $state = $engine->apply($state, $item, $npcName, $player);
                if ($item['kind'] === 'skip') {
                    continue;
                }
                $after = SentimentEngine::vectorAt($state, $item['gamets'], $parameters);
                $labels = SentimentEngine::labelsAt($state, $item['gamets'], $item['gametm'], $parameters);
                $changes = array_filter(array_map(static fn (string $key): int => $after[$key] - $before[$key], array_combine(SentimentClassifier::DIMENSIONS, SentimentClassifier::DIMENSIONS)));
                $timeline[] = ['time' => gameTime($item['gamets']), 'kind' => $item['kind'], 'text' => describe($item), 'changes' => $changes,
                    'before' => $before, 'labels' => $labels, 'labels_changed' => array_column($labels, 'displayName') !== array_column($labelsBefore, 'displayName')];
                printf("[%s] %s: %s\n", gameTime($item['gamets']), $item['kind'], describe($item));
                echo '  ' . ($changes === [] ? '(no change)' : implode(', ', array_map(
                    static fn (string $key, int $change): string => sprintf('%s %d→%d', $key, $before[$key], $after[$key]), array_keys($changes), $changes
                ))) . "\n";
                if ($timeline[array_key_last($timeline)]['labels_changed']) {
                    echo '  Labels: ' . labelText($labels, $showStrength) . "\n";
                }
            }
        }

        $cursor = $state['cursor'];
        $at = max((int) $cursor['event']['gamets'], (int) $cursor['diary']['gamets']);
        $vector = SentimentEngine::vectorAt($state, $at, $parameters);
        $labels = SentimentEngine::labelsAt($state, $at, 0, $parameters);
        $nonZero = array_filter($vector);
        arsort($nonZero);
        echo "Final: " . ($nonZero === [] ? 'all 0' : implode(', ', array_map(static fn (string $key, int $value): string => "{$key} {$value}", array_keys($nonZero), $nonZero)))
            . "\nLabels: " . labelText($labels, $showStrength) . "\nEvaluations: {$state['interactions']}\n";

        $written = null;
        if ($write) {
            if ($cursor['event']['id'] === 0 && $cursor['diary']['id'] === 0) {
                $written = 'nothing to store';
            } elseif (!WorkerUnit::tryLock(SentimentWorker::NAME, $characterId)) {
                $written = 'skipped: the worker is evaluating this NPC now';
            } else {
                try {
                    NpcSentiment::replace(SentimentWorker::snapshotOf($playthroughId, $characterId, $state, $parameters));
                    $written = 'stored; earlier snapshots replaced';
                } finally {
                    WorkerUnit::unlock(SentimentWorker::NAME, $characterId);
                }
            }
            echo "Write: {$written}\n";
        }
        echo "\n";
        $report[] = ['npc' => $npcName, 'id' => $characterId, 'vector' => $vector, 'labels' => $labels, 'evaluations' => (int) $state['interactions'],
            'timeline' => $timeline, 'written' => $written];
    }

    $cost = $connection->fetchAssociative(
        'SELECT COUNT(*) AS requests, SUM(cost) AS cost FROM core_llm_request_log WHERE id > :first AND purpose = :purpose',
        ['first' => $firstLogId, 'purpose' => SentimentEvaluator::LOG_PURPOSE]
    );
    $summary = $dryRun
        ? sprintf('Dry run: %d offline answers, no request sent or logged', $evaluator->requests)
        : sprintf('Real requests: %d (logged: %d); cache reads: %d; cost of the requests logged by this run: %s', $evaluator->requests,
            (int) $cost['requests'], $evaluator->cacheHits, (int) $cost['requests'] === 0 ? '$0' : ($cost['cost'] === null ? 'not reported' : sprintf('$%.6f', (float) $cost['cost'])));
    echo $summary . "\n";

    if (!isset($options['no-html'])) {
        $slug = static fn (string $text): string => trim((string) preg_replace('/[^a-z0-9_-]+/', '-', mb_strtolower($text)), '-_') ?: 'any';
        $path = $options['html'] ?? sys_get_temp_dir() . '/chim-sentiments/sentiment_report_from-'
            . $slug(isset($options['from']) ? ($report[0]['npc'] ?? 'any') : 'any') . '_to-' . $slug($player) . '.html';
        if (!is_dir(dirname($path)) && !mkdir(dirname($path), 0775, true) && !is_dir(dirname($path))) {
            throw new RuntimeException('Cannot create the report folder.');
        }
        $e = static fn (string $text): string => htmlspecialchars($text, ENT_QUOTES | ENT_SUBSTITUTE, 'UTF-8');
        $hostile = ['Fear', 'Distrust', 'Resentment', 'Hate', 'Contempt', 'Jealousy'];
        $html = '<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><title>Sentiment Report</title><style>'
            . 'body{font:14px/1.45 system-ui,sans-serif;margin:24px;color:#222;background:#fafafa}h1{font-size:22px}h2{font-size:18px;margin-top:32px}'
            . '.chip{display:inline-block;border:1px solid #c80;border-radius:10px;padding:1px 8px;margin:2px;color:#840}'
            . 'table{border-collapse:collapse;width:100%;background:#fff}td,th{border:1px solid #ddd;padding:4px 6px;vertical-align:top;text-align:left}'
            . '.bar{display:inline-block;height:8px;background:#3a3;vertical-align:middle}.bar.h{background:#c33}.n{white-space:nowrap}.up{color:#286b28}.down{color:#a22}'
            . '</style></head><body><h1>Sentiment Report: Feelings Toward ' . $e($player) . '</h1><p>' . $e("Save {$playthroughId}. Model: {$model}. {$summary}.") . '</p>';
        foreach ($report as $entry) {
            $html .= '<h2>' . $e("{$entry['npc']} (#{$entry['id']}) → {$player}") . '</h2><p>'
                . ($entry['labels'] === [] ? 'No relationship label yet.' : implode('', array_map(
                    static fn (array $label): string => '<span class="chip">' . $e(($label['displayName'] ?? $label['type']) . ($showStrength ? ' ' . $label['strength'] : '')) . '</span>', $entry['labels'])))
                . ' Evaluations: ' . $entry['evaluations'] . ($entry['written'] !== null ? '. Write: ' . $e($entry['written']) : '') . '</p><table>';
            foreach ($entry['vector'] as $key => $value) {
                $html .= '<tr><td class="n">' . $e($key) . '</td><td class="n">' . $value . '</td><td style="width:70%"><span class="bar' . (in_array($key, $hostile, true) ? ' h' : '')
                    . '" style="width:' . $value . '%"></span></td></tr>';
            }
            $html .= '</table><h3>Timeline</h3><table><tr><th>Game Time</th><th>Source</th><th>What Happened</th><th>Changes</th><th>Labels</th></tr>';
            foreach ($entry['timeline'] as $row) {
                $changes = implode('<br>', array_map(static fn (string $key, int $change): string => '<span class="' . ($change > 0 ? 'up' : 'down') . '">'
                    . sprintf('%s %+d', $key, $change) . '</span>', array_keys($row['changes']), $row['changes']));
                $html .= '<tr><td class="n">' . $e($row['time']) . '</td><td>' . $e($row['kind']) . '</td><td>' . $e($row['text']) . '</td><td class="n">'
                    . ($changes === '' ? '—' : $changes) . '</td><td>' . ($row['labels_changed'] ? $e(labelText($row['labels'], $showStrength)) : '') . '</td></tr>';
            }
            $html .= '</table>';
        }
        file_put_contents($path, $html . '</body></html>');
        echo 'HTML report written to ' . (realpath($path) ?: $path) . "\n";
    }
} catch (Throwable $exception) {
    fwrite(STDERR, $exception::class . ': ' . $exception->getMessage() . "\n");
    exit(1);
}

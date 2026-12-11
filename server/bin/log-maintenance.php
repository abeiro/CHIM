<?php

/**
 * Applies the log retention settings; meant to run from cron once a day.
 *
 *   php bin/log-maintenance.php
 *
 * Deletes LLM request log entries older than "llm_request_log_retention_days"
 * (config/config.inc.php). The default, 0, keeps every entry: the AI Responses
 * page, ratings and replays read them. Rated entries are always kept. At most
 * MAX_BATCHES batches of BATCH_SIZE rows go per run, so a first run on a large
 * table catches up over several days instead of holding the database. Prints
 * the result as JSON. The rotation of the runtime text logs is logrotate's job
 * (examples/services/chevo-logrotate).
 */
declare(strict_types=1);

use Chevo\Core\DbManager\Dao\LlmRequestLogDAO;
use Chevo\Core\DbManager\Database;
use Chevo\Lib\Logger;

require __DIR__ . '/../vendor/autoload.php';

const BATCH_SIZE = 1000;
const MAX_BATCHES = 50;

$applicationConfig = require __DIR__ . '/../config/config.inc.php';
$retentionDays = max(0, (int) ($applicationConfig['llm_request_log_retention_days'] ?? 0));
$report = ['llm_request_log_retention_days' => $retentionDays, 'llm_request_log_deleted' => 0];

if ($retentionDays > 0) {
    try {
        Database::boot();
        $cutoff = new DateTimeImmutable("-{$retentionDays} days");
        for ($batch = 0; $batch < MAX_BATCHES; $batch++) {
            $deleted = LlmRequestLogDAO::pruneBefore($cutoff, BATCH_SIZE);
            $report['llm_request_log_deleted'] += $deleted;
            if ($deleted < BATCH_SIZE) {
                break;
            }
        }
        if ($report['llm_request_log_deleted'] > 0) {
            Logger::log(Logger::INFO, 'Maintenance', "Deleted {$report['llm_request_log_deleted']} LLM request log entries older than {$retentionDays} days.");
        }
    } catch (Throwable $exception) {
        Logger::log(Logger::ERROR, 'Maintenance', 'Pruning the LLM request log failed (' . $exception::class . '): ' . $exception->getMessage());
        $report['error'] = 'Pruning the LLM request log failed; see the log.';
        echo json_encode($report, JSON_THROW_ON_ERROR | JSON_PRETTY_PRINT) . PHP_EOL;
        exit(1);
    }
}

echo json_encode($report, JSON_THROW_ON_ERROR | JSON_PRETTY_PRINT) . PHP_EOL;

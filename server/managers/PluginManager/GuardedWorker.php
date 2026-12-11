<?php

/**
 * Wraps a worker contributed by a plugin, so its failures count against the plugin like a failed hook.
 *
 * The worker is known on the command line as "<plugin id>:<worker name>".
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager;

use Chevo\Workers\WorkerInterface;
use Chevo\Workers\WorkerLimits;
use Chevo\Workers\WorkerReport;
use Throwable;

final class GuardedWorker implements WorkerInterface
{
    /**
     * Keeps the plugin's worker and the host that counts its failures.
     */
    public function __construct(
        private readonly PluginHost $host,
        private readonly string $pluginId,
        private readonly string $name,
        private readonly WorkerInterface $worker,
    ) {
    }

    /**
     * Returns "<plugin id>:<worker name>".
     */
    public function name(): string
    {
        return $this->name;
    }

    /**
     * Returns the plugin worker's description, or a fallback when it fails.
     */
    public function description(): string
    {
        try {
            return $this->worker->description();
        } catch (Throwable $exception) {
            $this->host->reportFailure($this->pluginId, "worker {$this->name}", $exception->getMessage());
            return "Worker of the plugin '{$this->pluginId}'.";
        }
    }

    /**
     * Counts the plugin worker's pending units; a failure counts as nothing pending.
     */
    public function pendingUnits(): int
    {
        try {
            return $this->worker->pendingUnits();
        } catch (Throwable $exception) {
            $this->host->reportFailure($this->pluginId, "worker {$this->name}", $exception->getMessage());
            return 0;
        }
    }

    /**
     * Runs the plugin worker; an exception becomes a failed report and a plugin failure.
     */
    public function run(WorkerLimits $limits): WorkerReport
    {
        try {
            return $this->worker->run($limits);
        } catch (Throwable $exception) {
            $message = $exception::class . ': ' . $exception->getMessage();
            $this->host->reportFailure($this->pluginId, "worker {$this->name}", $message);
            return WorkerReport::failed($this->name, $message);
        }
    }
}

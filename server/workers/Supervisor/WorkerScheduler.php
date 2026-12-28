<?php

/**
 * Decides which worker the supervisor runs next, and when, from how each
 * worker's last run ended.
 *
 * It does no input or output and reads no clock: the supervisor passes the
 * time in, so the decisions can be tested without waiting.
 *
 * - A run that left work (`more_pending`) is repeated soon.
 * - A run with nothing to do (`done`, `idle`) or that failed waits
 *   `idleSeconds`, then twice as long each time it again finds nothing, up
 *   to `maxIdleSeconds`.
 * - A run that produced something makes the workers listed after it due at
 *   once, because they work on what it produced (new memories are embedded,
 *   then summarized).
 * - A worker with an interval (a plugin's interval_seconds)
 *   runs again that long after each run that left no work, instead of
 *   waiting longer each time.
 * - A run that stopped because the game is paused is tried again after at
 *   most `GAME_WAIT_SECONDS`, and its wait does not grow.
 * - A running worker is not chosen again until its run is recorded, and two
 *   workers of one exclusive group never run at the same time.
 */
declare(strict_types=1);

namespace Chim\Workers\Supervisor;

use Chim\Workers\WorkerReport;
use InvalidArgumentException;

final class WorkerScheduler
{
    // The longest wait after a run that found the game paused.
    public const GAME_WAIT_SECONDS = 30;

    /** @var array<string, float> When each worker should run next, in seconds. */
    private array $dueAt = [];

    /** @var array<string, int> How long each worker waits now when it finds nothing to do. */
    private array $idleWait = [];

    /** @var array<string, int> Fixed waits between runs of interval workers, in seconds. */
    private array $intervals = [];

    /** @var array<string, bool> Workers running now => whether each was made due again meanwhile. */
    private array $running = [];

    /** @var array<string, int> The exclusive group of each grouped worker. */
    private array $groups = [];

    /**
     * Keeps the workers in the order they feed each other; all of them are due at once.
     *
     * @param list<string> $workers
     */
    public function __construct(
        private array $workers,
        private readonly int $pendingSeconds = 2,
        private readonly int $idleSeconds = 30,
        private readonly int $maxIdleSeconds = 300,
    ) {
        if ($workers === [] || $pendingSeconds < 0 || $idleSeconds < 1 || $maxIdleSeconds < $idleSeconds) {
            throw new InvalidArgumentException('The supervisor needs at least one worker and waits with idle <= max idle.');
        }
        foreach ($workers as $worker) {
            $this->dueAt[$worker] = 0.0;
            $this->idleWait[$worker] = $idleSeconds;
        }
    }

    /**
     * Replaces the planned workers, for example after a plugin was installed or switched off.
     *
     * Workers kept keep their plan; new ones are due at $now; removed ones are forgotten.
     *
     * @param list<string> $workers
     */
    public function replaceWorkers(array $workers, float $now): void
    {
        if ($workers === []) {
            throw new InvalidArgumentException('The supervisor needs at least one worker.');
        }
        $dueAt = [];
        $idleWait = [];
        foreach ($workers as $worker) {
            $dueAt[$worker] = $this->dueAt[$worker] ?? $now;
            $idleWait[$worker] = $this->idleWait[$worker] ?? $this->idleSeconds;
        }
        $this->workers = $workers;
        $this->dueAt = $dueAt;
        $this->idleWait = $idleWait;
    }

    /**
     * Sets the fixed wait of interval workers, replacing earlier ones; a worker not listed waits as usual.
     *
     * @param array<string, int> $intervals Worker name => seconds, at least 1.
     */
    public function setIntervals(array $intervals): void
    {
        $this->intervals = array_filter($intervals, static fn (int $seconds): bool => $seconds >= 1);
    }

    /**
     * Sets the groups of workers that must not run at the same time, replacing earlier ones.
     *
     * @param list<list<string>> $groups A worker belongs to at most one group.
     */
    public function setExclusiveGroups(array $groups): void
    {
        $this->groups = [];
        foreach (array_values($groups) as $group => $workers) {
            foreach ($workers as $worker) {
                $this->groups[$worker] = $group;
            }
        }
    }

    /**
     * Notes that a worker's run started; record() ends it.
     */
    public function started(string $worker): void
    {
        $this->running[$worker] = false;
    }

    /**
     * Returns the worker that has waited longest past its time, or null when none is due yet.
     *
     * When several are equally late, the one earlier in the list wins, so a
     * chain runs in order.
     */
    public function next(float $now): ?string
    {
        $chosen = null;
        foreach ($this->workers as $worker) {
            if ($this->dueAt[$worker] <= $now && !$this->blocked($worker)
                && ($chosen === null || $this->dueAt[$worker] < $this->dueAt[$chosen])) {
                $chosen = $worker;
            }
        }

        return $chosen;
    }

    /**
     * Returns how many seconds remain until some worker that may start is due, 0 when one already is.
     *
     * When every worker waits for a running one, it returns one second.
     */
    public function secondsUntilNext(float $now): float
    {
        $free = array_filter($this->dueAt, fn (string $worker): bool => !$this->blocked($worker), ARRAY_FILTER_USE_KEY);

        return $free === [] ? 1.0 : max(0.0, min($free) - $now);
    }

    /**
     * Returns when a worker runs next, in the same seconds as $now.
     */
    public function dueAt(string $worker): float
    {
        return $this->dueAt[$worker] ?? throw new InvalidArgumentException("Unknown worker '{$worker}'.");
    }

    /**
     * Makes a worker due now because new work was signalled for it, and resets its idle wait.
     */
    public function wake(string $worker, float $now): void
    {
        if (!isset($this->dueAt[$worker])) {
            throw new InvalidArgumentException("Unknown worker '{$worker}'.");
        }
        $this->makeDue($worker, $now);
    }

    /**
     * Plans a worker's next run from the status its last run ended with and the units it completed.
     *
     * $waitsForGame tells that the run stopped because the game is paused.
     */
    public function record(string $worker, string $status, int $unitsDone, float $now, bool $waitsForGame = false): void
    {
        $madeDue = $this->running[$worker] ?? false;
        $wasRunning = isset($this->running[$worker]);
        unset($this->running[$worker]);
        if (!isset($this->dueAt[$worker])) {
            // Removed by a reload while it ran.
            if ($wasRunning) {
                return;
            }
            throw new InvalidArgumentException("Unknown worker '{$worker}'.");
        }

        if ($status === WorkerReport::MORE_PENDING) {
            $this->dueAt[$worker] = $now + $this->pendingSeconds;
            $this->idleWait[$worker] = $this->idleSeconds;
        } elseif (isset($this->intervals[$worker])) {
            $this->dueAt[$worker] = $now + $this->intervals[$worker];
        } elseif ($waitsForGame) {
            // The player pauses often: the wait stays short so work resumes soon after the game does.
            $this->dueAt[$worker] = $now + min(self::GAME_WAIT_SECONDS, $this->idleSeconds);
            $this->idleWait[$worker] = $this->idleSeconds;
        } else {
            // Nothing left, nothing possible, or a failure: wait, longer each time it repeats.
            $wait = $unitsDone > 0 ? $this->idleSeconds : $this->idleWait[$worker];
            $this->dueAt[$worker] = $now + $wait;
            $this->idleWait[$worker] = $unitsDone > 0 ? $this->idleSeconds : min($wait * 2, $this->maxIdleSeconds);
        }

        if ($unitsDone > 0) {
            // What this worker produced is the input of the ones after it.
            $later = array_slice($this->workers, array_search($worker, $this->workers, true) + 1);
            foreach ($later as $nextWorker) {
                $this->makeDue($nextWorker, $now);
            }
        }
        // Signalled, or fed by an earlier worker, while it ran: the run may have missed that work.
        if ($madeDue) {
            $this->makeDue($worker, $now);
        }
    }

    /**
     * Makes a worker due at $now; one that is running is due again when its run is recorded.
     */
    private function makeDue(string $worker, float $now): void
    {
        $this->dueAt[$worker] = min($this->dueAt[$worker], $now);
        $this->idleWait[$worker] = $this->idleSeconds;
        if (isset($this->running[$worker])) {
            $this->running[$worker] = true;
        }
    }

    /**
     * Tells whether a worker is running, or another of its exclusive group is.
     */
    private function blocked(string $worker): bool
    {
        if (isset($this->running[$worker])) {
            return true;
        }
        if (!isset($this->groups[$worker])) {
            return false;
        }
        foreach (array_keys($this->running) as $other) {
            if (($this->groups[$other] ?? null) === $this->groups[$worker]) {
                return true;
            }
        }

        return false;
    }
}

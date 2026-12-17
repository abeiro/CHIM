<?php

/**
 * Runs NPC scripts: the assistant's programs of Papyrus calls, console lines, plan steps and control flow, advanced by
 * the npc-plan worker a few instructions at a time from what the game reports.
 *
 * A script runs as threads. The first (t0) runs the program; a parallel block starts one thread per branch and its
 * thread waits for all of them, or for the first (join any, which stops the others). Each thread keeps a stack of
 * frames (the list it is in, the next node, and a loop's round) and at most one operation it waits on: a Papyrus call
 * (script.call.*), a condition the game checks (script.watch.*), a plan step for one NPC (NpcPlanRunner::runLeaf, with
 * the thread's own held game task) or a wait in seconds. Variables are shared by every thread; the last write wins.
 *
 * Conditions are always evaluated by the game: an if or a repeat until sends a watch that checks once (timeout_s 0), a
 * wait_until one the game checks every poll_ms until it holds or times out, so a short moment is not missed between
 * the worker's runs.
 *
 * Each run executes at most TICK_BUDGET instructions; a script stops at MAX_EXECUTED instructions, MAX_WALL_SECONDS of
 * wall time, MAX_SPAWNED placed references, with at most MAX_CALLS_IN_FLIGHT calls running at once. A checkpoint is
 * kept at every top-level node. After another load a script made before the loaded time goes back to its last
 * checkpoint at or before that time, with that checkpoint's variables; a reference the game no longer has is marked
 * stale, and a node that uses it fails with stale_ref. A load from before the script marks it rewound.
 *
 * When a script ends, its game tasks are let go, player controls it took are given back, and with cleanup the
 * references it placed are disabled and deleted. Log lines use the channel NpcScript.
 */
declare(strict_types=1);

namespace Chim\Managers\NpcPlanManager;

use Chim\Lib\Logger;
use Chim\Managers\GameRpc\GameCallFailedException;
use Chim\Managers\GameRpc\GameRpcClient;
use Chim\Managers\GameRpc\GameRpcException;
use Chim\Managers\PluginManager\CoreEvents;
use Chim\Managers\ScheduleManager\ScheduleWorker;
use Doctrine\DBAL\Connection;
use DomainException;
use Throwable;

final class NpcScriptInterpreter
{
    // Advisory lock key for scripts, in the schedule worker's namespace; travel and stay also take LOCK_SCHEDULE.
    public const LOCK_SCRIPT = 708;
    public const TICK_BUDGET = 64;
    public const MAX_EXECUTED = 5000;
    public const MAX_CALLS_IN_FLIGHT = 8;
    public const MAX_SPAWNED = 20;
    public const MAX_WALL_SECONDS = 7200;
    private const MAX_CHECKPOINTS = 20;
    private const MAX_LOG = 30;
    private const TIMEOUT_MS = 2000;
    // Seconds an if or until condition waits for a free game watch slot before its node fails.
    private const BUSY_WATCH_LIMIT_S = 30;
    // How long one run keeps asking about a call or condition it just sent, so quick calls finish in the same run.
    private const QUICK_POLL_MS = 400;
    private const POLL_STEP_US = 50000;
    // Wall time one run may spend on a script.
    private const RUN_MS = 2500;
    // Functions that place a new reference, whose first argument is the base form.
    private const SPAWN_FUNCTIONS = ['placeatme', 'placeactoratme'];

    private float $runStarted = 0.0;
    // A papyrus or console node ran in this run and may have moved the game clock (a set hour, a wait), so this run's
    // clock reading is no longer safe to time a plan step from; such steps start on the next run.
    private bool $clockMoved = false;

    /** The game calls, the store and the plan runner whose steps scripts reuse. */
    public function __construct(
        private readonly Connection $connection,
        private readonly GameRpcClient $game,
        private readonly NpcPlanStore $store,
        private readonly NpcPlanRunner $runner,
    ) {
    }

    /**
     * Advances one script against one clock reading and returns what happened, for the worker's log.
     *
     * @param array{playthrough_id: string, session_id: string, gamets: int, witness: string} $scope
     */
    public function advance(string $scriptId, array $scope): string
    {
        $lock = [ScheduleWorker::LOCK_NAMESPACE, self::LOCK_SCRIPT];
        if (!$this->connection->convertToPHPValue($this->connection->fetchOne('SELECT pg_try_advisory_lock(?, ?)', $lock), 'boolean')) {
            return 'busy';
        }
        $this->runStarted = microtime(true);
        $this->clockMoved = false;
        try {
            $script = $this->store->find($scriptId);
            if ($script === null || $script['playthrough_id'] !== $scope['playthrough_id']) {
                return 'gone';
            }
            if ($script['status'] !== NpcPlanStore::ACTIVE) {
                return $this->tidyUp($script, $scope);
            }
            if ($script['session_id'] === null) {
                // The first run: the script starts at this clock reading, and so does its first checkpoint.
                $script['session_id'] = $scope['session_id'];
                $script['created_gamets'] = $scope['gamets'];
                $script['checkpoints'][0]['gamets'] = $scope['gamets'];
            } elseif ($script['session_id'] !== $scope['session_id']) {
                $this->rewind($script, $scope);
            }
            $lost = false;
            if ($script['status'] === NpcPlanStore::ACTIVE) {
                try {
                    $this->run($script, $scope);
                } catch (StaleReferenceException $error) {
                    $this->fail($script, 'script', 'stale_ref: ' . $error->getMessage());
                } catch (GameRpcException) {
                    // A lost reply can follow a game change. What this run settled is kept; the operation that lost its
                    // reply is on the row as sent (or written before sending) and is asked about on the next run.
                    $lost = true;
                }
            }
            if ($script['status'] !== NpcPlanStore::ACTIVE) {
                $script['release'] = ['kind' => 'script_end', 'session_id' => $scope['session_id']];
                Logger::log(Logger::INFO, 'NpcScript', "npc_script_ended script={$scriptId} status={$script['status']} reason=" . ($script['reason'] ?? '-'));
            }
            if (!$this->store->saveScript($script)) {
                return 'plan_changed';
            }
            $script['revision']++;
            if ($script['status'] !== NpcPlanStore::ACTIVE) {
                CoreEvents::planFinished($script);

                return $this->tidyUp($script, $scope);
            }

            return $lost ? 'game_unconfirmed' : 'running';
        } catch (GameRpcException) {
            // The load check (script.refs.check) lost its reply; the rewind runs again on the next run.
            return 'game_unconfirmed';
        } finally {
            $this->connection->fetchOne('SELECT pg_advisory_unlock(?, ?)', $lock);
        }
    }

    /**
     * Builds the starting state of a new script: one thread at the program's first node, no variables but the
     * cleanup choice, and the first checkpoint.
     *
     * @return array{threads: list<array<string, mixed>>, vars: array<string, mixed>, checkpoint: array<string, mixed>}
     */
    public static function initialState(bool $cleanup, int $gamets): array
    {
        $vars = ['$cleanup' => $cleanup, '$spawned' => [], '$log' => [], '$calls' => 0, '$threads' => 1, '$controls' => []];

        return ['threads' => [self::thread('t0', null, [])], 'vars' => $vars, 'checkpoint' => ['index' => 0, 'gamets' => $gamets, 'vars' => $vars]];
    }

    /**
     * Runs the script's threads round by round until each is blocked, the budget is spent or the script ends.
     *
     * @param array<string, mixed> $script
     */
    private function run(array &$script, array $scope): void
    {
        if (time() - strtotime((string) $script['created_at']) > self::MAX_WALL_SECONDS) {
            $this->fail($script, 'script', 'wall_clock_limit');

            return;
        }
        $budget = self::TICK_BUDGET;
        do {
            $moved = false;
            for ($index = 0; $index < count($script['threads']) && $script['status'] === NpcPlanStore::ACTIVE; $index++) {
                if ($script['threads'][$index]['state'] !== 'running' || $budget <= 0 || $this->outOfTime()) {
                    continue;
                }
                if ($this->stepThread($script, $index, $scope, $budget)) {
                    $moved = true;
                }
            }
        } while ($moved && $budget > 0 && $script['status'] === NpcPlanStore::ACTIVE && !$this->outOfTime());
        if ($script['executed'] > self::MAX_EXECUTED) {
            $this->fail($script, 'script', 'instruction_limit');
        }
        if ($script['status'] === NpcPlanStore::ACTIVE && $script['threads'][0]['state'] === 'done') {
            $script['status'] = 'completed';
            $script['reason'] = null;
        }
    }

    /**
     * Moves one thread on by one instruction or one settled operation. False when it is blocked.
     *
     * @param array<string, mixed> $script
     */
    private function stepThread(array &$script, int $index, array $scope, int &$budget): bool
    {
        $thread = &$script['threads'][$index];
        if ($thread['op'] !== null) {
            return $this->pollOperation($script, $index, $scope);
        }
        if ($thread['join'] !== null) {
            return $this->checkJoin($script, $index, $scope);
        }
        $frame = &$thread['frames'][count($thread['frames']) - 1];
        $list = self::listAt($script['program'], $frame['list']);
        if ($frame['loop'] !== null && $frame['loop']['check']) {
            return $this->loopCheck($script, $index, $scope);
        }
        if ($frame['i'] >= count($list)) {
            if ($frame['loop'] !== null) {
                $frame['loop']['count']++;
                $frame['loop']['check'] = true;
                $frame['i'] = 0;

                return true;
            }
            $this->popFrame($script, $index, $scope);

            return true;
        }
        $node = $list[$frame['i']];
        $budget--;
        $script['executed']++;
        try {
            return $this->execute($script, $index, $node, $scope);
        } catch (StaleReferenceException $error) {
            $this->nodeFailed($script, $index, $node, $scope, 'stale_ref: ' . $error->getMessage());

            return true;
        }
    }

    /**
     * Starts one node: a quick one (set, log, console) is done at once; the others leave an operation, a frame or
     * child threads that later runs settle.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $node
     */
    private function execute(array &$script, int $index, array $node, array $scope): bool
    {
        $thread = &$script['threads'][$index];
        switch ($node['type']) {
            case 'set':
                $current = $script['vars'][$node['var']] ?? 0;
                $script['vars'][$node['var']] = $node['add'] !== null
                    ? (is_int($current) || is_float($current) ? $current : 0) + $node['add']
                    : $this->resolve($script, $node['value']);
                $this->nextNode($script, $index, $scope);

                return true;
            case 'log':
                $this->log($script, $node['path'], $node['text']);
                $this->nextNode($script, $index, $scope);

                return true;
            case 'console':
                $this->console($script, $index, $node, $scope);

                return true;
            case 'papyrus':
                return $this->startCall($script, $index, $node, $scope);
            case 'if':
            case 'wait_until':
                $this->startWatch($script, $index, $node, $node['type'] === 'if' ? 'if' : 'wait_until', $scope);

                return true;
            case 'repeat':
                $thread['frames'][] = ['list' => [...self::frameTop($thread)['list'], self::frameTop($thread)['i'], 'body'], 'i' => 0,
                    'loop' => ['count' => 0, 'check' => true]];

                return true;
            case 'parallel':
                $children = [];
                foreach (array_keys($node['branches']) as $branch) {
                    $id = 't' . $script['vars']['$threads']++;
                    $script['threads'][] = self::thread($id, $thread['id'], [...self::frameTop($thread)['list'], self::frameTop($thread)['i'], 'branches', $branch]);
                    $children[] = $id;
                    // Appending may move the array; take the reference again.
                    $thread = &$script['threads'][$index];
                }
                $thread['join'] = ['children' => $children, 'mode' => $node['join']];
                Logger::log(Logger::INFO, 'NpcScript', "npc_script_parallel script={$script['plan_id']} node={$node['path']} threads=" . implode(',', $children));

                return true;
            case 'sleep':
                $thread['op'] = ['kind' => 'sleep', 'until' => microtime(true) + $node['seconds']];

                return true;
            default:
                if ($this->clockMoved) {
                    // Not started, so it does not count against the script's instruction limit.
                    $script['executed']--;

                    return false;
                }
                $step = $node['step'];
                $actor = null;
                if (isset($node['actor']['var'])) {
                    $form = $this->resolve($script, $node['actor']);
                    if (!self::isForm($form)) {
                        $this->nodeFailed($script, $index, $node + ['on_fail' => $step['on_fail'] === 'abort' ? 'abort' : 'skip'], $scope, "no_actor: {$node['actor']['var']} holds no actor");

                        return true;
                    }
                    $actor = ['plugin' => $form['plugin'], 'refid' => $form['id']];
                }
                $thread['op'] = ['kind' => 'leaf', 'step' => $step, 'character_id' => $node['actor']['character_id'] ?? null, 'actor' => $actor];
                NpcPlanRunner::startStep($thread['op']['step'], "script:" . substr($script['plan_id'], 0, 8) . ":{$thread['id']}:" . $script['executed'], $scope['gamets']);
                Logger::log(Logger::INFO, 'NpcScript', "npc_script_step_started script={$script['plan_id']} node={$node['path']} type={$node['type']}");

                return $this->pollOperation($script, $index, $scope);
        }
    }

    /**
     * Sends a papyrus node's call and waits briefly for it. The call is written to the row before it is sent, so a
     * lost reply sends the same call id again instead of a second call.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $node
     */
    private function startCall(array &$script, int $index, array $node, array $scope): bool
    {
        $running = 0;
        foreach ($script['threads'] as $thread) {
            $running += ($thread['op']['kind'] ?? null) === 'call' ? 1 : 0;
        }
        if ($running >= self::MAX_CALLS_IN_FLIGHT) {
            // Not started: give the instruction back and wait for a running call to return.
            $script['executed']--;

            return false;
        }
        $self = $node['self'] === null ? null : $this->resolve($script, $node['self']);
        $denied = NpcScriptValidator::deniedCall($node['script'], $node['function'], is_array($self) ? $self : null);
        if ($denied !== null) {
            $this->nodeFailed($script, $index, $node, $scope, "denied: {$denied}");

            return true;
        }
        $args = array_map(fn (array $arg): mixed => $this->resolve($script, $arg), $node['args']);
        $function = strtolower($node['function']);
        if (in_array($function, self::SPAWN_FUNCTIONS, true) && count($script['vars']['$spawned']) >= self::MAX_SPAWNED) {
            $this->nodeFailed($script, $index, $node, $scope, 'spawn_limit');

            return true;
        }
        if (in_array($function, ['setstage', 'delete'], true) && !($function === 'delete' && is_array($self) && ($self['plugin'] ?? '') === '')) {
            Logger::log(Logger::WARNING, 'NpcScript', "npc_script_risky_call script={$script['plan_id']} node={$node['path']} call={$node['script']}.{$node['function']}");
        }
        $callId = 'script:' . substr($script['plan_id'], 0, 8) . ':c' . (++$script['vars']['$calls']);
        $script['threads'][$index]['op'] = [
            'kind' => 'call', 'call_id' => $callId, 'node' => $node['path'], 'sent' => false, 'started' => microtime(true),
            'request' => ['call_id' => $callId, 'script' => $node['script'], 'function' => $node['function'], 'self' => $self, 'args' => $args],
        ];

        return $this->pollOperation($script, $index, $scope);
    }

    /**
     * Sends a condition to the game as a watch: once for if and until, every poll_ms for wait_until. A condition that
     * uses a stale reference, or a call the deny-list refuses once its variables are filled in, fails the node.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $node
     */
    private function startWatch(array &$script, int $index, array $node, string $purpose, array $scope): void
    {
        try {
            $condition = $this->conditionForGame($script, $purpose === 'until' ? $node['until'] : $node['cond']);
        } catch (StaleReferenceException $error) {
            $this->conditionRefused($script, $index, $node, $purpose, $scope, 'stale_ref: ' . $error->getMessage());

            return;
        } catch (DomainException $error) {
            $this->conditionRefused($script, $index, $node, $purpose, $scope, 'denied: ' . $error->getMessage());

            return;
        }
        $watchId = 'script:' . substr($script['plan_id'], 0, 8) . ':w' . (++$script['vars']['$calls']);
        $script['threads'][$index]['op'] = [
            'kind' => 'watch', 'watch_id' => $watchId, 'purpose' => $purpose, 'node' => $node['path'], 'sent' => false,
            'started' => microtime(true),
            'request' => [
                'watch_id' => $watchId,
                'condition' => $condition,
                'poll_ms' => $purpose === 'wait_until' ? $node['poll_ms'] : NpcScriptValidator::MIN_POLL_MS,
                'timeout_s' => $purpose === 'wait_until' ? $node['timeout_s'] : 0,
            ],
        ];
        $this->pollOperation($script, $index, $scope);
    }

    /**
     * A condition that could not be sent: a repeat's until with on_fail skip ends the loop (the loop's frame is the
     * thread's innermost); any other node fails as its on_fail says.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $node
     */
    private function conditionRefused(array &$script, int $index, array $node, string $purpose, array $scope, string $reason): void
    {
        if ($purpose === 'until' && ($node['on_fail'] ?? 'abort') === 'skip') {
            $this->log($script, $node['path'], "skipped: {$reason}");
            $this->popFrame($script, $index, $scope);

            return;
        }
        $this->nodeFailed($script, $index, $node, $scope, $reason);
    }

    /**
     * Checks the thread's operation, sending it first when it was not yet sent, and settles it once the game is done
     * with it. True when the thread moved on.
     *
     * @param array<string, mixed> $script
     */
    private function pollOperation(array &$script, int $index, array $scope): bool
    {
        $op = &$script['threads'][$index]['op'];
        switch ($op['kind']) {
            case 'sleep':
                if (microtime(true) < $op['until']) {
                    return false;
                }
                $op = null;
                $this->nextNode($script, $index, $scope);

                return true;
            case 'leaf':
                return $this->pollLeaf($script, $index, $scope);
            case 'call':
                return $this->pollCall($script, $index, $scope);
            case 'console':
                // A console line whose reply was lost: it may have run, so it is not sent again.
                $this->log($script, $op['node'], 'the game did not confirm this console line; not sent again');
                $op = null;
                $this->nextNode($script, $index, $scope);

                return true;
            default:
                return $this->pollWatch($script, $index, $scope);
        }
    }

    /**
     * A Papyrus call: sent once, then asked about until it returns, fails or runs past its time.
     *
     * @param array<string, mixed> $script
     */
    private function pollCall(array &$script, int $index, array $scope): bool
    {
        $op = $script['threads'][$index]['op'];
        $node = self::nodeAt($script['program'], $op['node']);
        $ids = ['playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'], 'call_id' => $op['call_id']];
        try {
            if (!$op['sent']) {
                if (!$this->persist($script)) {
                    throw new GameRpcException('The script changed meanwhile.');
                }
                $result = $this->game->call('script.call.apply', $ids + array_diff_key($op['request'], ['call_id' => true]), self::TIMEOUT_MS);
                $script['threads'][$index]['op']['sent'] = true;
                Logger::log(Logger::INFO, 'NpcScript', "npc_script_call script={$script['plan_id']} node={$node['path']} call={$node['script']}.{$node['function']} id={$op['call_id']}");
            } else {
                $result = $this->game->call('script.call.status', $ids, self::TIMEOUT_MS);
            }
            $deadline = microtime(true) + self::QUICK_POLL_MS / 1000;
            while (($result['state'] ?? null) === 'running' && microtime(true) < $deadline) {
                usleep(self::POLL_STEP_US);
                $result = $this->game->call('script.call.status', $ids, self::TIMEOUT_MS);
            }
        } catch (GameCallFailedException $error) {
            if ($error->errorCode === 'busy' && !$script['threads'][$index]['op']['sent']
                && microtime(true) - $op['started'] <= $node['timeout_s']) {
                // The game runs as many calls as it takes; this one stays unsent and is sent again on a later run,
                // until the node's own time is up.
                return false;
            }
            $script['threads'][$index]['op'] = null;
            $this->nodeFailed($script, $index, $node, $scope, "{$error->errorCode}: " . self::gameMessage($error));

            return true;
        }
        $state = $result['state'] ?? null;
        if ($state === 'running') {
            if (microtime(true) - $op['started'] <= $node['timeout_s']) {
                return false;
            }
            $this->releaseCall($op['call_id'], $scope);
            $script['threads'][$index]['op'] = null;
            $this->nodeFailed($script, $index, $node, $scope, 'call_timeout');

            return true;
        }
        $this->releaseCall($op['call_id'], $scope);
        $script['threads'][$index]['op'] = null;
        if ($state !== 'done') {
            $this->nodeFailed($script, $index, $node, $scope, $state === 'not_held' ? 'call_lost' : (string) ($result['reason'] ?? 'call_failed'));

            return true;
        }
        $value = $result['result'] ?? null;
        $this->clockMoved = true;
        $this->noteCall($script, $node, $op['request'], $value);
        if ($node['into'] !== null) {
            $script['vars'][$node['into']] = $value;
        }
        $this->nextNode($script, $index, $scope);

        return true;
    }

    /**
     * A condition the game checks: met, false (a one-time check that did not hold, or a wait_until that timed out) or
     * failed (a call of the condition was refused).
     *
     * @param array<string, mixed> $script
     */
    private function pollWatch(array &$script, int $index, array $scope): bool
    {
        $op = $script['threads'][$index]['op'];
        $node = self::nodeAt($script['program'], $op['node']);
        $ids = ['playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'], 'watch_id' => $op['watch_id']];
        try {
            if (!$op['sent']) {
                $result = $this->game->call('script.watch.start', $ids + array_diff_key($op['request'], ['watch_id' => true]), self::TIMEOUT_MS);
                $script['threads'][$index]['op']['sent'] = true;
            } else {
                $result = $this->game->call('script.watch.status', $ids, self::TIMEOUT_MS);
            }
            $deadline = microtime(true) + self::QUICK_POLL_MS / 1000;
            while ($op['purpose'] !== 'wait_until' && ($result['state'] ?? null) === 'running' && microtime(true) < $deadline) {
                usleep(self::POLL_STEP_US);
                $result = $this->game->call('script.watch.status', $ids, self::TIMEOUT_MS);
            }
        } catch (GameCallFailedException $error) {
            $limit = $op['purpose'] === 'wait_until' ? $node['timeout_s'] : self::BUSY_WATCH_LIMIT_S;
            if ($error->errorCode === 'busy' && !$script['threads'][$index]['op']['sent']
                && microtime(true) - ($op['started'] ?? microtime(true)) <= $limit) {
                // The game watches as many conditions as it takes; this one is neither met nor failed, and is sent
                // again on a later run, until its time is up.
                return false;
            }
            $script['threads'][$index]['op'] = null;
            $this->nodeFailed($script, $index, $node, $scope, "{$error->errorCode}: " . self::gameMessage($error));

            return true;
        }
        $state = $result['state'] ?? null;
        if ($state === 'running') {
            return false;
        }
        $this->releaseWatch($op['watch_id'], $scope);
        $script['threads'][$index]['op'] = null;
        $met = $state === 'met';
        if (!$met && !($state === 'failed' && ($result['reason'] ?? null) === 'timeout')) {
            $reason = $state === 'not_held' ? 'condition_lost' : (string) ($result['reason'] ?? 'condition_failed');
            if ($op['purpose'] === 'until' && ($node['on_fail'] ?? 'abort') === 'skip') {
                // A loop whose until cannot be checked ends; the thread goes on after it.
                $this->log($script, $node['path'], "skipped: {$reason}");
                $this->popFrame($script, $index, $scope);

                return true;
            }
            $this->nodeFailed($script, $index, $node, $scope, $reason);

            return true;
        }
        Logger::log(Logger::INFO, 'NpcScript', "npc_script_condition script={$script['plan_id']} node={$node['path']} purpose={$op['purpose']} met="
            . ($met ? 'yes' : 'no') . ' values=' . json_encode($result['last'] ?? null, JSON_UNESCAPED_SLASHES));
        $thread = &$script['threads'][$index];
        $frame = &$thread['frames'][count($thread['frames']) - 1];
        if ($op['purpose'] === 'until') {
            // The loop's own frame: met ends it, otherwise its next round starts.
            if ($met) {
                $this->popFrame($script, $index, $scope);
            } else {
                $frame['loop']['check'] = false;
            }

            return true;
        }
        if ($op['purpose'] === 'if') {
            $branch = $met ? 'then' : 'else';
            if ($node[$branch] === []) {
                $this->nextNode($script, $index, $scope);
            } else {
                $thread['frames'][] = ['list' => [...$frame['list'], $frame['i'], $branch], 'i' => 0, 'loop' => null];
            }

            return true;
        }
        if (!$met) {
            $this->nodeFailed($script, $index, $node, $scope, 'timeout');

            return true;
        }
        $this->nextNode($script, $index, $scope);

        return true;
    }

    /**
     * A plan step for one NPC, run by NpcPlanRunner with the thread's own held game task. travel and stay share the
     * schedule worker's lock; a busy lock waits for the next run.
     *
     * @param array<string, mixed> $script
     */
    private function pollLeaf(array &$script, int $index, array $scope): bool
    {
        $thread = &$script['threads'][$index];
        $op = &$thread['op'];
        $node = self::nodeAt($script['program'], self::nodePathOf($thread));
        $step = &$op['step'];
        if ($step['state'] === 'pending') {
            if (($step['not_before_gamets'] ?? 0) > $scope['gamets'] || $this->clockMoved) {
                return false;
            }
            NpcPlanRunner::startStep($step, "script:" . substr($script['plan_id'], 0, 8) . ":{$thread['id']}:" . $script['executed'], $scope['gamets']);
        }
        $scheduleLock = [ScheduleWorker::LOCK_NAMESPACE, ScheduleWorker::LOCK_SCHEDULE];
        $locked = false;
        if (in_array($step['type'], ['travel', 'stay'], true)) {
            $locked = $this->connection->convertToPHPValue($this->connection->fetchOne('SELECT pg_try_advisory_lock(?, ?)', $scheduleLock), 'boolean');
            if (!$locked) {
                return false;
            }
        }
        try {
            [$outcome, $reason] = $this->runner->runLeaf($script['plan_id'], (int) ($op['character_id'] ?? 0), $thread['release'], $step, $scope,
                function () use (&$script): bool {
                    return $this->persist($script);
                }, $op['actor'] ?? null);
        } finally {
            if ($locked) {
                $this->connection->fetchOne('SELECT pg_advisory_unlock(?, ?)', $scheduleLock);
            }
        }
        if ($outcome === 'plan_changed') {
            throw new GameRpcException('The script changed meanwhile.');
        }
        if ($outcome === 'running') {
            $step['reason'] = $reason;

            return false;
        }
        if ($thread['release'] !== null) {
            $this->runner->release($thread['release'], $scope);
            $thread['release'] = null;
        }
        Logger::log(Logger::INFO, 'NpcScript', "npc_script_step_{$outcome} script={$script['plan_id']} node={$node['path']} reason=" . ($reason ?? '-'));
        if ($outcome === 'done') {
            $op = null;
            $this->nextNode($script, $index, $scope);

            return true;
        }
        if ($outcome !== 'plan_failed' && $step['on_fail'] === 'retry' && $step['attempt'] <= $step['retries']) {
            $step['state'] = 'pending';
            $step['reason'] = $reason;
            $step['not_before_gamets'] = $scope['gamets'] + NpcPlanValidator::gametsOf(10);

            return true;
        }
        $op = null;
        $this->nodeFailed($script, $index, $node + ['on_fail' => $outcome === 'plan_failed' ? 'abort' : ($step['on_fail'] === 'abort' ? 'abort' : 'skip')], $scope, (string) $reason);

        return true;
    }

    /**
     * A repeat's check before each round: times counts the rounds, until asks the game once.
     *
     * @param array<string, mixed> $script
     */
    private function loopCheck(array &$script, int $index, array $scope): bool
    {
        $thread = &$script['threads'][$index];
        $frame = &$thread['frames'][count($thread['frames']) - 1];
        $node = self::nodeAt($script['program'], array_slice($frame['list'], 0, -1));
        if ($node['times'] !== null) {
            if ($frame['loop']['count'] >= $node['times']) {
                $this->popFrame($script, $index, $scope);
            } else {
                $frame['loop']['check'] = false;
            }

            return true;
        }
        if ($frame['loop']['count'] >= NpcScriptValidator::MAX_UNTIL) {
            $this->log($script, $node['path'], 'repeat stopped after ' . NpcScriptValidator::MAX_UNTIL . ' rounds (limit)');
            $this->popFrame($script, $index, $scope);

            return true;
        }
        $script['executed']++;
        $this->startWatch($script, $index, $node, 'until', $scope);

        return true;
    }

    /**
     * A parallel block's thread waits for its branches: all of them, or the first one for join any, which stops the
     * others. Finished branch threads are dropped from the row.
     *
     * @param array<string, mixed> $script
     */
    private function checkJoin(array &$script, int $index, array $scope): bool
    {
        $join = $script['threads'][$index]['join'];
        $states = [];
        foreach ($script['threads'] as $thread) {
            if (in_array($thread['id'], $join['children'], true)) {
                $states[$thread['id']] = $thread['state'];
            }
        }
        $done = array_keys($states, 'done', true);
        $finished = $join['mode'] === 'any' ? $done !== [] : count($done) === count($join['children']);
        if (!$finished) {
            return false;
        }
        foreach ($script['threads'] as $position => $thread) {
            if (in_array($thread['id'], $join['children'], true) && $thread['state'] === 'running') {
                $this->stopThread($script, $position, $scope);
            }
        }
        $children = $join['children'];
        $parent = $script['threads'][$index]['id'];
        $script['threads'] = array_values(array_filter($script['threads'], static fn (array $thread): bool => !self::descendsFrom($thread, $children, $script['threads'])));
        $index = (int) array_search($parent, array_column($script['threads'], 'id'), true);
        $script['threads'][$index]['join'] = null;
        $this->nextNode($script, $index, $scope);

        return true;
    }

    /**
     * Runs a console node at once; the game answers when it ran the line. The line is written to the row as sent
     * first, so a lost reply moves on instead of running it twice (see pollOperation).
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $node
     */
    private function console(array &$script, int $index, array $node, array $scope): void
    {
        $self = $node['self'] === null ? null : $this->resolve($script, $node['self']);
        $denied = NpcScriptValidator::deniedConsole($node['command'], is_array($self) ? $self : null);
        if ($denied !== null) {
            $this->nodeFailed($script, $index, $node, $scope, "denied: {$denied}");

            return;
        }
        $script['threads'][$index]['op'] = ['kind' => 'console', 'node' => $node['path']];
        if (!$this->persist($script)) {
            throw new GameRpcException('The script changed meanwhile.');
        }
        try {
            $this->game->call('script.console', [
                'playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'],
                'call_id' => 'script:' . substr($script['plan_id'], 0, 8) . ':k' . (++$script['vars']['$calls']),
                'command' => $node['command'], 'self' => $self,
            ], self::TIMEOUT_MS);
        } catch (GameCallFailedException $error) {
            $script['threads'][$index]['op'] = null;
            $this->nodeFailed($script, $index, $node, $scope, "{$error->errorCode}: " . self::gameMessage($error));

            return;
        } catch (GameRpcException $error) {
            // A line the broker never passed on to the game is sent again on the next run; one that may have
            // reached the game stays marked, so it is not run twice.
            if ($error->notForwarded) {
                $script['threads'][$index]['op'] = null;
            }
            throw $error;
        }
        $script['threads'][$index]['op'] = null;
        $this->clockMoved = true;
        Logger::log(Logger::INFO, 'NpcScript', "npc_script_console script={$script['plan_id']} node={$node['path']} command=" . mb_substr($node['command'], 0, 120));
        $this->nextNode($script, $index, $scope);
    }

    /**
     * A node that failed: skip goes on with the next node; abort ends the script failed, naming the node.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $node
     */
    private function nodeFailed(array &$script, int $index, array $node, array $scope, string $reason): void
    {
        Logger::log(Logger::INFO, 'NpcScript', "npc_script_node_failed script={$script['plan_id']} node={$node['path']} on_fail=" . ($node['on_fail'] ?? 'abort') . " reason={$reason}");
        if (($node['on_fail'] ?? 'abort') === 'skip') {
            $this->log($script, $node['path'], "skipped: {$reason}");
            $this->nextNode($script, $index, $scope);

            return;
        }
        $script['threads'][$index]['state'] = 'failed';
        $script['threads'][$index]['reason'] = $reason;
        $this->fail($script, $node['path'], $reason);
    }

    /**
     * Ends the script failed; its game tasks are let go by tidyUp.
     *
     * @param array<string, mixed> $script
     */
    private function fail(array &$script, string $path, string $reason): void
    {
        $script['status'] = 'failed';
        $script['reason'] = mb_substr("{$path}: {$reason}", 0, 500);
    }

    /**
     * The thread moves past its current node. A top-level node of the main thread leaves a checkpoint.
     *
     * @param array<string, mixed> $script
     */
    private function nextNode(array &$script, int $index, array $scope): void
    {
        $thread = &$script['threads'][$index];
        $thread['frames'][count($thread['frames']) - 1]['i']++;
        if ($index === 0 && count($thread['frames']) === 1) {
            $checkpoint = ['index' => $thread['frames'][0]['i'], 'gamets' => $scope['gamets'], 'vars' => array_diff_key($script['vars'], ['$log' => true])];
            $script['checkpoints'] = array_slice([...$script['checkpoints'], $checkpoint], -self::MAX_CHECKPOINTS);
        }
    }

    /**
     * Leaves the current list: the thread ends when it was its last frame, otherwise its block node is done.
     *
     * @param array<string, mixed> $script
     */
    private function popFrame(array &$script, int $index, array $scope): void
    {
        $thread = &$script['threads'][$index];
        array_pop($thread['frames']);
        if ($thread['frames'] === []) {
            $thread['state'] = 'done';

            return;
        }
        $this->nextNode($script, $index, $scope);
    }

    /**
     * Stops a running thread (join any): lets its call, condition or game task go; its own branch threads stop too.
     *
     * @param array<string, mixed> $script
     */
    private function stopThread(array &$script, int $position, array $scope): void
    {
        $thread = &$script['threads'][$position];
        $this->releaseOperation($thread, $scope);
        $thread['state'] = 'cancelled';
        foreach ($script['threads'] as $other => $candidate) {
            if ($candidate['parent'] === $thread['id'] && $candidate['state'] === 'running') {
                $this->stopThread($script, $other, $scope);
            }
        }
    }

    /**
     * After another load: a load from before the script marks it rewound; otherwise it goes back to its last
     * checkpoint at or before the loaded time, and references the game no longer has are marked stale.
     *
     * @param array<string, mixed> $script
     */
    private function rewind(array &$script, array $scope): void
    {
        $script['session_id'] = $scope['session_id'];
        foreach ($script['threads'] as &$thread) {
            // The load dropped every call, condition and task of the old one.
            $thread['release'] = null;
        }
        unset($thread);
        if ($scope['gamets'] < $script['created_gamets']) {
            $script['status'] = 'rewound';
            $script['reason'] = 'loaded_before_script';

            return;
        }
        $checkpoint = $script['checkpoints'][0];
        foreach ($script['checkpoints'] as $candidate) {
            if ($candidate['gamets'] <= $scope['gamets']) {
                $checkpoint = $candidate;
            }
        }
        $script['checkpoints'] = array_values(array_filter($script['checkpoints'], static fn (array $kept): bool => $kept['gamets'] <= $checkpoint['gamets']));
        $log = $script['vars']['$log'] ?? [];
        $script['vars'] = $checkpoint['vars'] + ['$log' => $log];
        $script['vars']['$threads'] = 1;
        $script['threads'] = [self::thread('t0', null, [])];
        $script['threads'][0]['frames'][0]['i'] = $checkpoint['index'];
        $stale = $this->markStale($script, $scope);
        $this->log($script, 'script', "rewound to node {$checkpoint['index']} after a load" . ($stale === [] ? '' : '; stale: ' . implode(', ', $stale)));
        Logger::log(Logger::INFO, 'NpcScript', "npc_script_rewound script={$script['plan_id']} index={$checkpoint['index']} gamets={$scope['gamets']} stale=" . implode(',', $stale));
    }

    /**
     * Asks the game which forms of the variables and placed references it still has, and marks the rest stale.
     * Returns the names of the stale variables.
     *
     * @param array<string, mixed> $script
     * @return list<string>
     */
    private function markStale(array &$script, array $scope): array
    {
        $refs = [];
        foreach ($script['vars'] as $name => $value) {
            if (!str_starts_with((string) $name, '$') && self::isForm($value) && $value['plugin'] === '') {
                $refs[$name] = ['plugin' => '', 'id' => $value['id']] + (self::isForm($value['base'] ?? null) ? ['base' => $value['base']] : self::baseOf($script, $value));
            }
        }
        if ($refs === []) {
            return [];
        }
        $answer = $this->game->call('script.refs.check', [
            'playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'], 'refs' => array_values($refs),
        ], self::TIMEOUT_MS);
        $states = $answer['refs'] ?? [];
        $stale = [];
        foreach (array_keys($refs) as $position => $name) {
            $state = $states[$position]['state'] ?? 'missing';
            if ($state !== 'ok' && $state !== 'disabled') {
                $script['vars'][$name] = ['stale_ref' => $state, 'was' => $script['vars'][$name]];
                $stale[] = $name;
            }
        }

        return $stale;
    }

    /**
     * When a script has ended: lets every game task, call and condition it holds go, gives back player controls it
     * took and, with cleanup, disables and deletes the references it placed. Only in the load it last ran in. A script
     * rewound by a load from before it changed nothing in that game, so only its tasks are let go; and only placed
     * references the game still has with the same base are deleted, as a load can give their ids to other forms.
     *
     * @param array<string, mixed> $script
     */
    private function tidyUp(array $script, array $scope): string
    {
        if (($script['release']['kind'] ?? null) !== 'script_end') {
            return 'ended';
        }
        if ($script['release']['session_id'] === $scope['session_id']) {
            foreach ($script['threads'] as &$thread) {
                $this->releaseOperation($thread, $scope);
                $thread['state'] = $thread['state'] === 'running' ? 'cancelled' : $thread['state'];
            }
            unset($thread);
        }
        if ($script['release']['session_id'] === $scope['session_id'] && $script['status'] !== 'rewound') {
            $controls = $script['vars']['$controls'] ?? [];
            if (($controls['disabled'] ?? false) === true) {
                $this->sendQuietly($script, $scope, 'script.console', ['command' => 'EnablePlayerControls', 'self' => null]);
            }
            if (($controls['ai_driven'] ?? false) === true) {
                $this->sendQuietly($script, $scope, 'script.call.apply', ['script' => 'Game', 'function' => 'SetPlayerAIDriven', 'self' => null, 'args' => [false]]);
            }
            $spawned = $script['vars']['$spawned'] ?? [];
            if (($script['vars']['$cleanup'] ?? false) === true && $spawned !== []) {
                $refs = array_map(static fn (array $placed): array => ['plugin' => '', 'id' => $placed['id']] + ($placed['base'] === null ? [] : ['base' => $placed['base']]), $spawned);
                try {
                    $states = $this->game->call('script.refs.check', [
                        'playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'], 'refs' => $refs,
                    ], self::TIMEOUT_MS)['refs'] ?? [];
                } catch (GameCallFailedException $error) {
                    $states = [];
                    Logger::log(Logger::INFO, 'NpcScript', "npc_script_tidy_refused script={$script['plan_id']} method=script.refs.check error=" . mb_substr($error->getMessage(), 0, 200));
                }
                // Any other lost reply leaves release set, so the next run tidies again; every step above is safe to repeat.
                foreach ($refs as $position => $ref) {
                    $state = $states[$position]['state'] ?? 'unchecked';
                    if ($state !== 'ok' && $state !== 'disabled') {
                        Logger::log(Logger::INFO, 'NpcScript', "npc_script_cleanup_skipped script={$script['plan_id']} ref={$ref['id']} state={$state}");
                        continue;
                    }
                    $form = ['plugin' => '', 'id' => $ref['id']];
                    $this->sendQuietly($script, $scope, 'script.call.apply', ['script' => 'ObjectReference', 'function' => 'Disable', 'self' => $form, 'args' => [false]]);
                    $this->sendQuietly($script, $scope, 'script.call.apply', ['script' => 'ObjectReference', 'function' => 'Delete', 'self' => $form, 'args' => []]);
                }
            }
        }
        $this->connection->executeStatement(
            'UPDATE core_npc_plan SET release = NULL, threads = ?, updated_at = now() WHERE plan_id = ? AND release IS NOT NULL',
            [json_encode($script['threads'], JSON_THROW_ON_ERROR), $script['plan_id']]
        );
        Logger::log(Logger::INFO, 'NpcScript', "npc_script_tidied script={$script['plan_id']} spawned=" . count($script['vars']['$spawned'] ?? [])
            . ' cleanup=' . (($script['vars']['$cleanup'] ?? false) ? 'yes' : 'no'));

        return 'released';
    }

    /**
     * Lets a thread's operation go: its call, its condition, or its plan step's held game task.
     *
     * @param array<string, mixed> $thread
     */
    private function releaseOperation(array &$thread, array $scope): void
    {
        $op = $thread['op'];
        if (($op['kind'] ?? null) === 'call' && $op['sent']) {
            $this->releaseCall($op['call_id'], $scope);
        } elseif (($op['kind'] ?? null) === 'watch' && $op['sent']) {
            $this->releaseWatch($op['watch_id'], $scope);
        }
        if ($thread['release'] !== null) {
            try {
                $this->runner->release($thread['release'], $scope);
            } catch (GameRpcException) {
                // The game may have gone; a new load drops the task anyway.
            }
            $thread['release'] = null;
        }
        $thread['op'] = null;
    }

    /**
     * Sends one tidy-up call and waits briefly for it; a refusal is logged, not raised.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $fields
     */
    private function sendQuietly(array &$script, array $scope, string $method, array $fields): void
    {
        $callId = 'script:' . substr($script['plan_id'], 0, 8) . ':e' . (++$script['vars']['$calls']);
        $ids = ['playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'], 'call_id' => $callId];
        try {
            $result = $this->game->call($method, $ids + $fields, self::TIMEOUT_MS);
            $deadline = microtime(true) + self::QUICK_POLL_MS / 1000;
            while ($method === 'script.call.apply' && ($result['state'] ?? null) === 'running' && microtime(true) < $deadline) {
                usleep(self::POLL_STEP_US);
                $result = $this->game->call('script.call.status', $ids, self::TIMEOUT_MS);
            }
            if ($method === 'script.call.apply') {
                $this->releaseCall($callId, $scope);
            }
        } catch (Throwable $error) {
            Logger::log(Logger::INFO, 'NpcScript', "npc_script_tidy_refused script={$script['plan_id']} method={$method} error=" . mb_substr($error->getMessage(), 0, 200));
        }
    }

    /**
     * Remembers what a returned call changed: a placed reference (for the spawn cap, staleness and cleanup) and
     * player controls a script took away (given back when it ends).
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $node
     * @param array<string, mixed> $request
     */
    private function noteCall(array &$script, array $node, array $request, mixed $value): void
    {
        $function = strtolower($node['function']);
        if (in_array($function, self::SPAWN_FUNCTIONS, true) && self::isForm($value)) {
            $base = self::isForm($request['args'][0] ?? null) ? ['plugin' => $request['args'][0]['plugin'], 'id' => $request['args'][0]['id']] : null;
            $script['vars']['$spawned'][] = ['id' => $value['id'], 'base' => $base];
        }
        if ($function === 'disableplayercontrols') {
            $script['vars']['$controls']['disabled'] = true;
        } elseif ($function === 'enableplayercontrols') {
            $script['vars']['$controls']['disabled'] = false;
        } elseif ($function === 'setplayeraidriven') {
            $script['vars']['$controls']['ai_driven'] = ($request['args'][0] ?? true) !== false;
        }
    }

    /**
     * A stored value as the game takes it: literals, forms {plugin, id}, lists and variables' current values.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $value
     * @throws StaleReferenceException When a variable holds a reference the game no longer has.
     */
    private function resolve(array $script, array $value): mixed
    {
        if (array_key_exists('lit', $value)) {
            return $value['lit'];
        }
        if (isset($value['form'])) {
            return $value['form'];
        }
        if (isset($value['list'])) {
            return array_map(fn (array $item): mixed => $this->resolve($script, $item), $value['list']);
        }
        if (isset($value['var'])) {
            $current = $script['vars'][$value['var']] ?? null;
            if (is_array($current) && isset($current['stale_ref'])) {
                throw new StaleReferenceException($value['var']);
            }

            return $current;
        }

        return null;
    }

    /**
     * A stored condition as the game evaluates it: operands become {call: {...}} with resolved arguments, or {value}.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $condition
     * @return array<string, mixed>
     * @throws DomainException When the deny-list refuses a call with its resolved self.
     * @throws StaleReferenceException When a variable holds a reference the game no longer has.
     */
    private function conditionForGame(array $script, array $condition): array
    {
        foreach (['all', 'any'] as $join) {
            if (isset($condition[$join])) {
                return [$join => array_map(fn (array $item): array => $this->conditionForGame($script, $item), $condition[$join])];
            }
        }
        if (isset($condition['not'])) {
            return ['not' => $this->conditionForGame($script, $condition['not'])];
        }
        $operand = function (?array $side) use ($script): ?array {
            if ($side === null) {
                return null;
            }
            if (isset($side['call'])) {
                $call = $side['call'];
                $self = $call['self'] === null ? null : $this->resolve($script, $call['self']);
                $denied = NpcScriptValidator::deniedCall($call['script'], $call['function'], is_array($self) ? $self : null);
                if ($denied !== null) {
                    throw new DomainException($denied);
                }

                return ['call' => [
                    'script' => $call['script'], 'function' => $call['function'], 'self' => $self,
                    'args' => array_map(fn (array $arg): mixed => $this->resolve($script, $arg), $call['args']),
                ]];
            }

            return ['value' => $this->resolve($script, $side)];
        };
        $game = ['left' => $operand($condition['left'])];
        if ($condition['op'] !== null) {
            $game['op'] = $condition['op'];
            $game['right'] = $operand($condition['right']);
        }

        return $game;
    }

    /**
     * Adds a line to the script's own log (the last MAX_LOG lines are kept) and the server log.
     *
     * @param array<string, mixed> $script
     */
    private function log(array &$script, string $path, string $text): void
    {
        $script['vars']['$log'] = array_slice([...($script['vars']['$log'] ?? []), "{$path}: " . mb_substr($text, 0, 300)], -self::MAX_LOG);
        Logger::log(Logger::INFO, 'NpcScript', "npc_script_log script={$script['plan_id']} node={$path} text=" . mb_substr($text, 0, 200));
    }

    /**
     * Writes the script before a game call that may change the game, so a lost reply still knows what was sent.
     *
     * @param array<string, mixed> $script
     */
    private function persist(array &$script): bool
    {
        if (!$this->store->saveScript($script)) {
            return false;
        }
        $script['revision']++;

        return true;
    }

    /**
     * Lets a call go in the game; one the game no longer holds is let go already. A lost reply is only logged: the
     * call's result is settled already, and the game drops what it holds on the next load.
     */
    private function releaseCall(string $callId, array $scope): void
    {
        try {
            $this->game->call('script.call.release', ['playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'], 'call_id' => $callId], self::TIMEOUT_MS);
        } catch (GameCallFailedException) {
        } catch (GameRpcException $error) {
            Logger::log(Logger::INFO, 'NpcScript', "npc_script_release_unconfirmed id={$callId} error=" . mb_substr($error->getMessage(), 0, 200));
        }
    }

    /** Stops a watch in the game; a lost reply is only logged, as for releaseCall. */
    private function releaseWatch(string $watchId, array $scope): void
    {
        try {
            $this->game->call('script.watch.release', ['playthrough_id' => $scope['playthrough_id'], 'session_id' => $scope['session_id'], 'watch_id' => $watchId], self::TIMEOUT_MS);
        } catch (GameCallFailedException) {
        } catch (GameRpcException $error) {
            Logger::log(Logger::INFO, 'NpcScript', "npc_script_release_unconfirmed id={$watchId} error=" . mb_substr($error->getMessage(), 0, 200));
        }
    }

    /** True once this run used its wall time. */
    private function outOfTime(): bool
    {
        return (microtime(true) - $this->runStarted) * 1000 >= self::RUN_MS;
    }

    /**
     * A new thread at the start of the list at $list.
     *
     * @param list<int|string> $list
     * @return array<string, mixed>
     */
    private static function thread(string $id, ?string $parent, array $list): array
    {
        return ['id' => $id, 'parent' => $parent, 'state' => 'running', 'frames' => [['list' => $list, 'i' => 0, 'loop' => null]], 'op' => null,
            'join' => null, 'release' => null, 'reason' => null];
    }

    /**
     * The thread's innermost frame.
     *
     * @param array<string, mixed> $thread
     * @return array<string, mixed>
     */
    private static function frameTop(array $thread): array
    {
        return $thread['frames'][count($thread['frames']) - 1];
    }

    /**
     * The list of nodes at a path of keys from the program ([] is the program, [2, 'then'] the then list of node 2).
     *
     * @param list<array<string, mixed>> $program
     * @param list<int|string> $keys
     * @return list<array<string, mixed>>
     */
    private static function listAt(array $program, array $keys): array
    {
        $list = $program;
        foreach ($keys as $key) {
            $list = $list[$key];
        }

        return $list;
    }

    /**
     * The node at a path of keys, or by its stored path text ("program[2].then[0]").
     *
     * @param list<array<string, mixed>> $program
     * @param list<int|string>|string $keys
     * @return array<string, mixed>
     */
    private static function nodeAt(array $program, array|string $keys): array
    {
        if (is_string($keys)) {
            preg_match_all('/\[(\d+)\]|\.([a-z]+)/', substr($keys, strlen('program')), $parts, PREG_SET_ORDER);
            $keys = array_map(static fn (array $part): int|string => ($part[2] ?? '') !== '' ? $part[2] : (int) $part[1], $parts);
        }

        return self::listAt($program, $keys);
    }

    /**
     * The path of the node a thread is at: its innermost list and index.
     *
     * @param array<string, mixed> $thread
     * @return list<int|string>
     */
    private static function nodePathOf(array $thread): array
    {
        $frame = self::frameTop($thread);

        return [...$frame['list'], $frame['i']];
    }

    /**
     * True when the thread is one of $roots or was started, at any depth, by one of them.
     *
     * @param array<string, mixed> $thread
     * @param list<string> $roots
     * @param list<array<string, mixed>> $threads
     */
    private static function descendsFrom(array $thread, array $roots, array $threads): bool
    {
        $parents = array_column($threads, 'parent', 'id');
        for ($id = $thread['id']; $id !== null; $id = $parents[$id] ?? null) {
            if (in_array($id, $roots, true)) {
                return true;
            }
        }

        return false;
    }

    /** True for a form value {plugin, id}. */
    private static function isForm(mixed $value): bool
    {
        return is_array($value) && is_string($value['plugin'] ?? null) && is_string($value['id'] ?? null);
    }

    /**
     * The base a placed reference was made from, so the game can tell a reused id apart.
     *
     * @param array<string, mixed> $script
     * @param array<string, mixed> $value
     * @return array<string, mixed>
     */
    private static function baseOf(array $script, array $value): array
    {
        foreach ($script['vars']['$spawned'] ?? [] as $spawned) {
            if ($spawned['id'] === $value['id'] && $spawned['base'] !== null) {
                return ['base' => $spawned['base']];
            }
        }

        return [];
    }

    /** The game's readable refusal without the client's prefix. */
    private static function gameMessage(GameCallFailedException $error): string
    {
        return mb_substr(preg_replace('/^The game answered [a-z_]+: /', '', $error->getMessage()) ?? $error->getMessage(), 0, 400);
    }
}

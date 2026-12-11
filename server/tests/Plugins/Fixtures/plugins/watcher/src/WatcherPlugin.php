<?php

/**
 * Test plugin used by tests/Plugins: deferred and save events, a worker and an action.
 *
 * Its npc.registered handler fails for character 13, and its worker fails
 * when FixtureLog::$events holds "fail-worker", so tests can see failures.
 */
declare(strict_types=1);

namespace ExtFixtures\Watcher;

use Chevo\Managers\PluginManager\Api\ActionCall;
use Chevo\Managers\PluginManager\Api\ActionContract;
use Chevo\Managers\PluginManager\Api\ActionOutcome;
use Chevo\Managers\PluginManager\Api\ActionProvider;
use Chevo\Managers\PluginManager\Api\PluginInterface;
use Chevo\Managers\PluginManager\Api\PluginRegistrar;
use Chevo\Managers\PluginManager\Api\Hooks;
use Chevo\Managers\PluginManager\Api\Payload\ContextSectionsPayload;
use Chevo\Managers\PluginManager\Api\Payload\PlaythroughDeletedEvent;
use Chevo\Managers\PluginManager\Api\Payload\PlaythroughStartedEvent;
use Chevo\Managers\PluginManager\Api\Payload\SaveEvent;
use Chevo\Tests\Plugins\Support\FixtureLog;
use Chevo\Workers\WorkerInterface;
use Chevo\Workers\WorkerLimits;
use Chevo\Workers\WorkerReport;
use RuntimeException;

final class WatcherPlugin implements PluginInterface
{
    /**
     * Registers the test handlers, worker and action.
     */
    public function register(PluginRegistrar $registrar): void
    {
        FixtureLog::$registered[] = 'watcher';
        $registrar->on(Hooks::PLAYTHROUGH_DELETED, static function (PlaythroughDeletedEvent $event): void {
            if ($event->playthroughId === 'unlucky') {
                throw new RuntimeException('unlucky playthrough');
            }
            FixtureLog::$events[] = "deleted:{$event->playthroughId}";
        });
        $registrar->on(Hooks::PLAYTHROUGH_STARTED, static function (PlaythroughStartedEvent $event): void {
            FixtureLog::$events[] = "playthrough:{$event->playthroughId}";
        });
        $registrar->on(Hooks::SAVE_CREATED, static function (SaveEvent $event): void {
            FixtureLog::$events[] = "save:{$event->gamets}";
        });
        $registrar->worker(new class implements WorkerInterface {
            public function name(): string
            {
                return 'tidy';
            }

            public function description(): string
            {
                return 'Tidies test data.';
            }

            public function pendingUnits(): int
            {
                return 2;
            }

            public function run(WorkerLimits $limits): WorkerReport
            {
                if (in_array('fail-worker', FixtureLog::$events, true)) {
                    throw new RuntimeException('worker broken on purpose');
                }
                $report = new WorkerReport('tidy');
                $report->unitsDone = 2;

                return $report->finish(0);
            }
        });
        $registrar->action(new class implements ActionProvider {
            public function name(): string
            {
                return 'ShareRumor';
            }

            public function description(ContextSectionsPayload $context): ?string
            {
                return $context->npcCharacterId === null ? null : 'Tell the listener a rumor you heard.';
            }

            public function declaration(): ActionContract
            {
                return ActionContract::server('ShareRumor');
            }

            public function execute(ActionCall $call): ActionOutcome
            {
                return ActionOutcome::accepted($call->reply->message() . ' *whispers*');
            }
        });
    }
}

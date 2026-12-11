<?php

/**
 * Lists the background workers by their command-line name: chevo's own, then those of enabled plugins.
 *
 * Plugin workers are named "<plugin id>:<worker name>" and are only
 * loaded when created.
 */
declare(strict_types=1);

namespace Chevo\Workers;

use Chevo\Managers\PluginManager\PluginHost;
use Chevo\Workers\BglEnroll\BglEnrollWorker;
use Chevo\Workers\BglLetters\BglLettersWorker;
use Chevo\Workers\BglLife\BglLifeWorker;
use Chevo\Workers\BglTrack\BglTrackWorker;
use Chevo\Workers\BiographyAutofill\BiographyAutofillWorker;
use Chevo\Workers\DynamicBiography\DynamicBiographyWorker;
use Chevo\Workers\PluginEvents\PluginEventsWorker;
use Chevo\Workers\GameplayOghma\GameplayOghmaWorker;
use Chevo\Workers\IndividualMemory\IndividualMemoryWorker;
use Chevo\Workers\MemoryContext\MemoryContextWorker;
use Chevo\Workers\MemoryEmbedding\MemoryEmbeddingWorker;
use Chevo\Workers\MemorySources\MemorySourcesWorker;
use Chevo\Workers\MiddleTerm\MiddleTermMemoryWorker;
use Chevo\Workers\QuestAssets\QuestAssetsWorker;
use Chevo\Workers\Relationships\RelationshipWorker;
use Chevo\Workers\WaitDiary\WaitDiaryWorker;
use InvalidArgumentException;

final class WorkerRegistry
{
    // Every core worker, by name. A new core worker is added here and nowhere else.
    private const WORKERS = [
        BglEnrollWorker::NAME => BglEnrollWorker::class,
        BglLettersWorker::NAME => BglLettersWorker::class,
        BglLifeWorker::NAME => BglLifeWorker::class,
        BglTrackWorker::NAME => BglTrackWorker::class,
        BiographyAutofillWorker::NAME => BiographyAutofillWorker::class,
        DynamicBiographyWorker::NAME => DynamicBiographyWorker::class,
        PluginEventsWorker::NAME => PluginEventsWorker::class,
        GameplayOghmaWorker::NAME => GameplayOghmaWorker::class,
        IndividualMemoryWorker::NAME => IndividualMemoryWorker::class,
        MemoryContextWorker::NAME => MemoryContextWorker::class,
        MemoryEmbeddingWorker::NAME => MemoryEmbeddingWorker::class,
        MemorySourcesWorker::NAME => MemorySourcesWorker::class,
        MiddleTermMemoryWorker::NAME => MiddleTermMemoryWorker::class,
        QuestAssetsWorker::NAME => QuestAssetsWorker::class,
        RelationshipWorker::NAME => RelationshipWorker::class,
        WaitDiaryWorker::NAME => WaitDiaryWorker::class,
    ];

    /**
     * Returns the names of every worker.
     *
     * @return array<int, string>
     */
    public static function names(): array
    {
        return [...array_keys(self::WORKERS), ...PluginHost::shared()->workerNames()];
    }

    /**
     * Creates the worker with this name, with its default settings.
     *
     * @throws InvalidArgumentException When no worker has this name.
     */
    public static function create(string $name): WorkerInterface
    {
        if (isset(self::WORKERS[$name])) {
            $class = self::WORKERS[$name];
            return new $class();
        }

        return PluginHost::shared()->worker($name) ?? throw new InvalidArgumentException(
            "Unknown worker '{$name}'. Known workers: " . implode(', ', self::names()) . '.'
        );
    }
}

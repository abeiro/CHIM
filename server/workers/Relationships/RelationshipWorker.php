<?php

/** Runs one relationship evaluation when an exact settled source adapter is available. */
declare(strict_types=1);

namespace Chim\Workers\Relationships;

use Chim\Workers\TextCompletion;
use Chim\Workers\WorkerInterface;
use Chim\Workers\WorkerLimits;
use Chim\Workers\WorkerReport;
use InvalidArgumentException;
use RuntimeException;
use Throwable;

final readonly class RelationshipWorker implements WorkerInterface
{
    public const NAME = 'relationships';

    /** Uses the persisted qualified source by default and stays idle until eligible proof is admitted. */
    public function __construct(
        private ?RelationshipWorkSource $source = new AcknowledgedRelationshipSource(),
        private ?TextCompletion $completion = null
    ) {
    }

    /** Exposes the stable CLI name. */
    public function name(): string
    {
        return self::NAME;
    }

    /** Describes the single qualified evaluation unit. */
    public function description(): string
    {
        return 'Evaluates a bounded batch of fully delivered direct dialogue for one directed relationship.';
    }

    /** Discovery and --check do not create claims or call a provider. */
    public function pendingUnits(): int
    {
        try {
            return $this->source?->pendingUnits() ?? 0;
        } catch (Throwable) {
            // The CLI prints exception messages for --check.
            throw new RuntimeException('relationship_source_unavailable');
        }
    }

    /** Claims at most one batch even if the caller supplies larger CLI limits. */
    public function run(WorkerLimits $limits): WorkerReport
    {
        if ($this->source === null) {
            return WorkerReport::idle(self::NAME, 'qualified_source_unavailable');
        }
        if ($limits->reached(0)) {
            return WorkerReport::idle(self::NAME, 'limit_reached');
        }

        try {
            return $this->process($this->source);
        } catch (Throwable $exception) {
            \Chim\Lib\Logger::log(\Chim\Lib\Logger::ERROR, 'RelationshipWorker', 'Reading the relationship source failed (' . $exception::class . ')');
            return WorkerReport::failed(self::NAME, 'relationship_source_unavailable');
        }
    }

    /** Processes an exact source claim within the caller's one-batch limit. */
    private function process(RelationshipWorkSource $source): WorkerReport
    {
        $work = $source->claim();
        if ($work === null) {
            return WorkerReport::idle(self::NAME, 'no_claimable_batch');
        }
        $report = new WorkerReport(self::NAME);
        $evaluator = new RelationshipEvaluator($this->completion ?? new RelationshipTextCompletion($work->connectorId));
        try {
            $proposal = $evaluator->evaluate($work->lines, $work->affinity, $work->type);
        } catch (\Chim\Drivers\Llm\Exception\ModelDeferred) {
            // Release the exact lease through the normal retry path. A sent call still counts.
            $source->fail($work, 'model_busy');
            return $report->deferred();
        } catch (InvalidArgumentException) {
            return $this->reportFailure($source, $report, $work, 'invalid_evaluation');
        } catch (Throwable) {
            return $this->reportFailure($source, $report, $work, 'evaluation_failed');
        }
        if ($proposal === null) {
            return $this->reportFailure($source, $report, $work, 'invalid_evaluation');
        }

        if ($source->publish($work, $proposal)) {
            $report->unitsDone++;
        } else {
            $report->unitsSkipped++;
        }

        return $report->finish($this->pendingUnits());
    }

    /** Records only a fixed reason so provider responses and dialogue never enter the CLI report. */
    private function reportFailure(RelationshipWorkSource $source, WorkerReport $report, RelationshipWork $work, string $reason): WorkerReport
    {
        if ($source->fail($work, $reason)) {
            $report->addFailure('batch', $reason);
        } else {
            $report->unitsSkipped++;
        }

        return $report->finish($this->pendingUnits());
    }
}

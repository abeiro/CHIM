<?php

/** Adapts persisted, acknowledged dialogue evidence to one worker evaluation. */
declare(strict_types=1);

namespace Chim\Workers\Relationships;

use Chim\Core\Entities\Relationships\RelationshipProposal;
use Chim\Core\Entities\System\RelationshipWorkState;
use Chim\Core\Entities\System\LlmConnector;
use Chim\Drivers\Llm\ModelSlot;
use Chim\Drivers\Llm\Exception\ModelDeferred;

final class AcknowledgedRelationshipSource implements RelationshipWorkSource
{
    /** Counts ready work without starting a provider request. */
    public function pendingUnits(): int
    {
        return RelationshipWorkState::pendingUnits();
    }

    /** Carries the captured lease and source revision across the provider call. */
    public function claim(): ?RelationshipWork
    {
        // A busy model must not consume one of the three evaluation attempts.
        $item = RelationshipWorkState::claim(static function (int $id) use (&$slot): bool {
            if (!ModelSlot::enabled()) {
                return true;
            }
            $connector = LlmConnector::findById($id);
            try {
                $slot = $connector === null ? null : ModelSlot::reserve($connector);
                return true;
            } catch (ModelDeferred) {
                return false;
            }
        });
        if ($item === null) {
            return null;
        }

        return new RelationshipWork(
            $item['claim'],
            $item['connector'],
            $item['lines'],
            $item['affinity'],
            $item['type'],
            $item['witness'],
            $slot ?? null
        );
    }

    /** Publishes the result only while its captured source remains current. */
    public function publish(RelationshipWork $work, RelationshipProposal $proposal): bool
    {
        return RelationshipWorkState::finish($work->claim, $work->connectorId, $work->witness, $proposal);
    }

    /** Makes a failed attempt eligible only after backoff and within the attempt cap. */
    public function fail(RelationshipWork $work, string $reason): bool
    {
        return RelationshipWorkState::finish($work->claim, $work->connectorId, $work->witness, null);
    }
}

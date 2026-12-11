<?php

/** Adapts persisted, acknowledged dialogue evidence to one worker evaluation. */
declare(strict_types=1);

namespace Chevo\Workers\Relationships;

use Chevo\Core\Entities\Relationships\RelationshipProposal;
use Chevo\Core\Entities\System\RelationshipWorkState;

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
        $item = RelationshipWorkState::claim();
        if ($item === null) {
            return null;
        }

        return new RelationshipWork(
            $item['claim'],
            $item['connector'],
            $item['lines'],
            $item['affinity'],
            $item['type'],
            $item['witness']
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

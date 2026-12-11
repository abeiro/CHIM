<?php

/** Defines the qualified source and guarded publication boundary for the worker. */
declare(strict_types=1);

namespace Chevo\Workers\Relationships;

use Chevo\Core\Entities\Relationships\RelationshipProposal;

interface RelationshipWorkSource
{
    /** Counts ready batches without creating claims or calling a provider. */
    public function pendingUnits(): int;

    /**
     * Claims at most one current batch and records the attempt before returning.
     * The adapter must prevent overlap and bound retries after crashes, including lease expiry.
     */
    public function claim(): ?RelationshipWork;

    /**
     * Rechecks the exact claim, grant, evidence, control, author revision and lock in one transaction.
     * Finalizes no-change or stages one durable offer. A stale claim returns false.
     */
    public function publish(RelationshipWork $work, RelationshipProposal $proposal): bool;

    /** Releases a current failed claim with bounded retry/backoff. A stale claim returns false. */
    public function fail(RelationshipWork $work, string $reason): bool;
}

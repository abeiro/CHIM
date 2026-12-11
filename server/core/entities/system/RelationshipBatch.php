<?php

/**
 * Names one acknowledged relationship exchange waiting for the worker, for application code.
 *
 * Batches are claimed, retried and offered only through RelationshipWorkState
 * and RelationshipSession, which keep the DAO's leases and attempt limit.
 * This class adds no second way to save the rows.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\Entities\Base\AbstractRelationshipBatch;

final class RelationshipBatch extends AbstractRelationshipBatch
{
}

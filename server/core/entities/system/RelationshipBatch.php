<?php

/**
 * Names one acknowledged relationship exchange waiting for the worker, for application code.
 *
 * Batches are claimed, retried and offered only through RelationshipWorkState
 * and RelationshipSession, which keep the DAO's leases and attempt limit.
 * This class adds no second way to save the rows.
 */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\Entities\Base\AbstractRelationshipBatch;

final class RelationshipBatch extends AbstractRelationshipBatch
{
}

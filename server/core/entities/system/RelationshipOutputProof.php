<?php

/**
 * Names one delivered segment proof of the current relationship grant for application code.
 *
 * Proofs are recorded and read only through RelationshipSession, which keeps
 * the DAO's capped insert and pruning.
 * This class adds no second way to save the rows.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\Entities\Base\AbstractRelationshipOutputProof;

final class RelationshipOutputProof extends AbstractRelationshipOutputProof
{
}

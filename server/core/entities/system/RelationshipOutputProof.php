<?php

/**
 * Names one delivered segment proof of the current relationship grant for application code.
 *
 * Proofs are recorded and read only through RelationshipSession, which keeps
 * the DAO's capped insert and pruning.
 * This class adds no second way to save the rows.
 */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\Entities\Base\AbstractRelationshipOutputProof;

final class RelationshipOutputProof extends AbstractRelationshipOutputProof
{
}

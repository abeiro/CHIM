<?php

/**
 * Names one issued relationship checkpoint row for application code.
 *
 * The name differs from the RelationshipCheckpoint value object, which holds
 * the decoded state. Rows are stored and read only through RelationshipSession
 * and RelationshipWorkState, which keep the DAO's insert-once SQL.
 * This class adds no second way to save the rows.
 */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\Entities\Base\AbstractRelationshipCheckpoint;

final class RelationshipCheckpointRecord extends AbstractRelationshipCheckpoint
{
}

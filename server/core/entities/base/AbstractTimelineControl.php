<?php

/**
 * Maps the single row that orders saves and loads.
 *
 * The row is created by the migration only. control_revision grows with every
 * save or load; background workers compare it to drop results computed
 * before one. Migration Version20261106120000 archives the retired load
 * fence columns (load_generation, current_client_load_id, last_order_gamets,
 * guarded_mode, registration_protocol) in chevo_retired_20261106 and drops them.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\Base;

use DateTimeImmutable;
use Doctrine\ORM\Mapping as ORM;

#[ORM\Entity]
#[ORM\Table(name: 'core_timeline_control')]
class AbstractTimelineControl
{
    #[ORM\Id]
    #[ORM\Column(name: 'control_id', type: 'smallint')]
    protected int $controlId = 1;

    #[ORM\Column(name: 'control_revision', type: 'bigint', options: ['default' => 0])]
    protected int $controlRevision = 0;

    #[ORM\Column(name: 'updated_at', type: 'datetime_immutable', options: ['default' => 'CURRENT_TIMESTAMP'])]
    protected DateTimeImmutable $updatedAt;
}

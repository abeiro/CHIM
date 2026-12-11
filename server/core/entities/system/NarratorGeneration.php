<?php

/**
 * Names the claim of one narrator reply being generated, for application code.
 *
 * Claims are taken and released only through NarratorBranches.
 * This class adds no second way to save the rows.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\Entities\Base\AbstractNarratorGeneration;

final class NarratorGeneration extends AbstractNarratorGeneration
{
}

<?php

/**
 * Names one immutable line of a narrator's private history for application code.
 *
 * Entries are appended and their histories read only through NarratorBranches.
 * This class adds no second way to save the rows.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\Entities\Base\AbstractNarratorTranscript;

final class NarratorTranscript extends AbstractNarratorTranscript
{
}

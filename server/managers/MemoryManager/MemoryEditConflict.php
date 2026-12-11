<?php

/**
 * Raised inside a memory undo when one of its memories was changed since; the whole undo is then refused as a conflict.
 */
declare(strict_types=1);

namespace Chevo\Managers\MemoryManager;

use RuntimeException;

final class MemoryEditConflict extends RuntimeException
{
}

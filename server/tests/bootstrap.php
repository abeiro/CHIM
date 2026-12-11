<?php

/**
 * Prepares the test run: the tests expect "Player", whatever name this machine has configured.
 */
declare(strict_types=1);

use Chevo\Core\Entities\System\ApiBadge;
use Chevo\Lib\PlayerName;
use Chevo\Tests\Support\AbsentSharedKeyStore;

require __DIR__ . '/../vendor/autoload.php';

PlayerName::set('');
ApiBadge::useSharedKeys(new AbsentSharedKeyStore());

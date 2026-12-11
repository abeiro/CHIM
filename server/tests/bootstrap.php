<?php

/**
 * Prepares the test run: the tests expect "Player", whatever name this machine has configured.
 */
declare(strict_types=1);

use Chim\Core\Entities\System\ApiBadge;
use Chim\Lib\PlayerName;
use Chim\Tests\Support\AbsentSharedKeyStore;

require __DIR__ . '/../vendor/autoload.php';

PlayerName::set('');
ApiBadge::useSharedKeys(new AbsentSharedKeyStore());

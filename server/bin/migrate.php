<?php

/**
 * Runs every pending database migration from the command line, the way the
 * status page's "Run migrations" button does.
 *
 *   php bin/migrate.php
 *
 * Unlike "vendor/bin/doctrine-migrations migrate", it first renames the
 * applied migrations of a database that comes from chevo (recorded as
 * Chevo\Migrations) to Chim\Migrations, so they are not run again. Stop the
 * workers and notify-server and take a backup first, as for any migration.
 */
declare(strict_types=1);

use Chim\Managers\ServerStatus\ServerStatus;

require __DIR__ . '/../vendor/autoload.php';

try {
    $applied = ServerStatus::runPendingMigrations();
} catch (Throwable $error) {
    fwrite(STDERR, 'Migrations failed: ' . $error->getMessage() . PHP_EOL);
    exit(1);
}

echo $applied === []
    ? 'No migration was pending.' . PHP_EOL
    : 'Applied ' . count($applied) . ' migrations: ' . implode(', ', $applied) . PHP_EOL;

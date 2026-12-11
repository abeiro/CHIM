<?php

/**
 * Provides Doctrine Migrations with the application's PostgreSQL settings.
 */
declare(strict_types=1);

$config = require __DIR__ . '/../../config/config.inc.php';

return [
    'driver' => 'pdo_pgsql',
    'host' => $config['host'],
    'port' => $config['port'],
    'dbname' => $config['database'],
    'user' => $config['username'],
    'password' => $config['password'],
    'sslmode' => 'disable',
];

<?php

/**
 * Creates the application's shared Doctrine EntityManager.
 */
declare(strict_types=1);

use Doctrine\DBAL\DriverManager;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\EntityManagerInterface;
use Doctrine\ORM\ORMSetup;

/**
 * Builds a Doctrine EntityManager from the application database settings.
 *
 * @param array{host: string, port: int|string, database: string, username: string, password: string} $databaseConfig
 */
function createEntityManager(array $databaseConfig): EntityManagerInterface
{
    $ormConfiguration = ORMSetup::createAttributeMetadataConfiguration(
        [__DIR__ . '/../entities'],
        false
    );
    $ormConfiguration->enableNativeLazyObjects(true);
    $connection = DriverManager::getConnection([
        'driver' => 'pdo_pgsql',
        'host' => $databaseConfig['host'],
        'port' => $databaseConfig['port'],
        'dbname' => $databaseConfig['database'],
        'user' => $databaseConfig['username'],
        'password' => $databaseConfig['password'],
        'sslmode' => 'disable',
    ], $ormConfiguration);

    return new EntityManager($connection, $ormConfiguration);
}

<?php

/**
 * Renames the migrations a chevo installation recorded so the chim code recognises them.
 *
 * The server was called chevo until it moved into CHIM_4, and Doctrine stored every
 * executed migration under the Chevo\Migrations namespace. The same classes are now
 * Chim\Migrations, so without this rename Doctrine sees all of them as new and would
 * run them again on a database that already has them.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager;

use Doctrine\DBAL\Connection;

final class LegacyMigrationNames
{
    private const TABLE = 'doctrine_migration_versions';
    private const OLD_PREFIX = 'Chevo\\Migrations\\';
    private const NEW_PREFIX = 'Chim\\Migrations\\';

    /**
     * Counts the executed migrations still recorded under the chevo namespace.
     *
     * Only reads. Returns 0 when the migration table does not exist yet.
     */
    public static function count(Connection $connection): int
    {
        if (!self::tableExists($connection)) {
            return 0;
        }

        return (int) $connection->fetchOne(
            'SELECT count(*) FROM ' . self::TABLE . ' WHERE left(version, ?) = ?',
            [strlen(self::OLD_PREFIX), self::OLD_PREFIX]
        );
    }

    /**
     * Renames every Chevo\Migrations row to Chim\Migrations in one transaction and returns how many it renamed.
     *
     * A chevo row whose chim twin is already recorded is removed instead, so the rename
     * never hits the table's primary key. Running it again changes nothing.
     */
    public static function rename(Connection $connection): int
    {
        if (self::count($connection) === 0) {
            return 0;
        }

        $length = strlen(self::OLD_PREFIX);

        return (int) $connection->transactional(static function (Connection $db) use ($length): int {
            $db->executeStatement(
                'DELETE FROM ' . self::TABLE . ' AS legacy WHERE left(legacy.version, ?) = ?'
                    . ' AND EXISTS (SELECT 1 FROM ' . self::TABLE . ' AS current'
                    . ' WHERE current.version = ? || substr(legacy.version, ?))',
                [$length, self::OLD_PREFIX, self::NEW_PREFIX, $length + 1]
            );

            return $db->executeStatement(
                'UPDATE ' . self::TABLE . ' SET version = ? || substr(version, ?) WHERE left(version, ?) = ?',
                [self::NEW_PREFIX, $length + 1, $length, self::OLD_PREFIX]
            );
        });
    }

    /**
     * Tells whether the Doctrine migration table exists in the current schema.
     */
    private static function tableExists(Connection $connection): bool
    {
        return $connection->fetchOne('SELECT to_regclass(?)', [self::TABLE]) !== null;
    }
}

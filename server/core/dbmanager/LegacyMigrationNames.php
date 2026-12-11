<?php

/**
 * Renames the applied migrations a database recorded under chevo's namespace,
 * Chevo\Migrations, to the Chim\Migrations namespace the code uses now.
 *
 * The server was called chevo before it moved into the CHIM_4 repository. Its
 * migrations kept their version numbers but changed namespace, so a database
 * that comes from chevo lists every applied migration under the old name:
 * Doctrine then reports all of them as unknown and all of them as new, and
 * would run them again. Renaming the rows first lets Doctrine see them as
 * applied.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager;

use Doctrine\DBAL\Connection;
use Doctrine\DBAL\ParameterType;

final class LegacyMigrationNames
{
    // Doctrine Migrations' default table, which core/dbmanager/migrations.php keeps.
    private const TABLE = 'doctrine_migration_versions';
    private const OLD_NAMESPACE = 'Chevo\\Migrations\\';
    private const NEW_NAMESPACE = 'Chim\\Migrations\\';

    /**
     * Counts the applied migrations still recorded under chevo's namespace.
     *
     * A database that never ran a migration has none. It only reads.
     */
    public static function countOld(Connection $connection): int
    {
        if (!self::tableExists($connection)) {
            return 0;
        }

        return (int) $connection->fetchOne(
            'SELECT count(*) FROM ' . self::TABLE . ' WHERE left(version, :length) = :old',
            ['length' => strlen(self::OLD_NAMESPACE), 'old' => self::OLD_NAMESPACE],
            ['length' => ParameterType::INTEGER]
        );
    }

    /**
     * Moves every applied migration from chevo's namespace to chim's and returns how many it moved.
     *
     * Everything happens in one transaction, and running it again changes
     * nothing. A migration recorded under both names keeps only its chim row,
     * so the rename never collides with the table's primary key.
     */
    public static function rename(Connection $connection): int
    {
        if (!self::tableExists($connection)) {
            return 0;
        }
        $parameters = [
            'length' => strlen(self::OLD_NAMESPACE),
            'old' => self::OLD_NAMESPACE,
            'new' => self::NEW_NAMESPACE,
        ];
        $types = ['length' => ParameterType::INTEGER];

        return $connection->transactional(static function (Connection $connection) use ($parameters, $types): int {
            $duplicates = $connection->executeStatement(
                'DELETE FROM ' . self::TABLE . ' legacy'
                    . ' WHERE left(legacy.version, :length) = :old'
                    . ' AND EXISTS (SELECT 1 FROM ' . self::TABLE . ' renamed'
                    . ' WHERE renamed.version = :new || substr(legacy.version, :length + 1))',
                $parameters,
                $types
            );
            $renamed = $connection->executeStatement(
                'UPDATE ' . self::TABLE . ' SET version = :new || substr(version, :length + 1)'
                    . ' WHERE left(version, :length) = :old',
                $parameters,
                $types
            );

            return (int) $duplicates + (int) $renamed;
        });
    }

    /**
     * Tells whether the migrations table exists in the connection's search path.
     */
    private static function tableExists(Connection $connection): bool
    {
        return (bool) $connection->fetchOne('SELECT to_regclass(:table) IS NOT NULL', ['table' => self::TABLE]);
    }
}

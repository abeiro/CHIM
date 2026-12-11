<?php

/**
 * Checks that a database coming from chevo gets its applied migrations renamed
 * from Chevo\Migrations to Chim\Migrations, once and without collisions.
 */
declare(strict_types=1);

namespace Chim\Tests\DbManager;

use Chim\Core\DbManager\LegacyMigrationNames;
use Chim\Tests\SaveState\Support\PostgresTestSchema;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\DriverManager;
use PHPUnit\Framework\TestCase;

final class LegacyMigrationNamesTest extends TestCase
{
    private Connection $connection;
    private string $schema;

    /**
     * Connects to the test database and works in a new, empty schema.
     */
    protected function setUp(): void
    {
        $this->connection = DriverManager::getConnection(PostgresTestSchema::connectionParameters());
        $this->schema = 'chim_test_legacy_migrations_' . bin2hex(random_bytes(4));
        $this->connection->executeStatement('CREATE SCHEMA ' . $this->schema);
        $this->connection->executeStatement('SET search_path TO ' . $this->schema);
    }

    /**
     * Drops the schema and its table.
     */
    protected function tearDown(): void
    {
        $this->connection->executeStatement('DROP SCHEMA IF EXISTS ' . $this->schema . ' CASCADE');
        $this->connection->close();
    }

    /**
     * A database that never ran a migration has no table, so there is nothing to count or rename.
     */
    public function testDoesNothingWithoutTheMigrationsTable(): void
    {
        self::assertSame(0, LegacyMigrationNames::countOld($this->connection));
        self::assertSame(0, LegacyMigrationNames::rename($this->connection));
    }

    /**
     * Old names move to the new namespace, a migration recorded under both keeps one row, and a second run changes nothing.
     */
    public function testRenamesOldNamesOnceAndKeepsOneRowPerMigration(): void
    {
        $this->createMigrationsTable([
            'Chevo\\Migrations\\Version20261027130000',
            'Chevo\\Migrations\\Version20261027150000',
            'Chim\\Migrations\\Version20261027150000',
            'Chim\\Migrations\\Version20261222090000',
        ]);

        self::assertSame(2, LegacyMigrationNames::countOld($this->connection));
        self::assertSame(2, LegacyMigrationNames::rename($this->connection));

        self::assertSame(0, LegacyMigrationNames::countOld($this->connection));
        self::assertSame([
            'Chim\\Migrations\\Version20261027130000',
            'Chim\\Migrations\\Version20261027150000',
            'Chim\\Migrations\\Version20261222090000',
        ], $this->versions());
        self::assertSame(0, LegacyMigrationNames::rename($this->connection));
    }

    /**
     * Creates Doctrine's migrations table, as Doctrine Migrations does, holding the given versions.
     *
     * @param list<string> $versions
     */
    private function createMigrationsTable(array $versions): void
    {
        $this->connection->executeStatement(
            'CREATE TABLE doctrine_migration_versions'
                . ' (version VARCHAR(191) NOT NULL PRIMARY KEY, executed_at TIMESTAMP(0) DEFAULT NULL, execution_time INT DEFAULT NULL)'
        );
        foreach ($versions as $version) {
            $this->connection->insert('doctrine_migration_versions', ['version' => $version]);
        }
    }

    /**
     * Returns every recorded version, sorted.
     *
     * @return list<string>
     */
    private function versions(): array
    {
        return $this->connection->fetchFirstColumn('SELECT version FROM doctrine_migration_versions ORDER BY version');
    }
}

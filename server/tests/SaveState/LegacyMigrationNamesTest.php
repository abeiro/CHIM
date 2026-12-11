<?php

/**
 * Renames migrations recorded by a chevo installation to their chim names, on a disposable PostgreSQL schema.
 */
declare(strict_types=1);

namespace Chim\Tests\SaveState;

use Chim\Core\DbManager\LegacyMigrationNames;
use Chim\Tests\SaveState\Support\PostgresTestSchema;
use PHPUnit\Framework\TestCase;

final class LegacyMigrationNamesTest extends TestCase
{
    private ?PostgresTestSchema $schema = null;

    /**
     * Creates the temporary schema, or skips without PostgreSQL.
     */
    protected function setUp(): void
    {
        $this->schema = PostgresTestSchema::create();
        if ($this->schema === null) {
            self::markTestSkipped('PostgreSQL test database (CHIM_TEST_DATABASE_URL) is not available.');
        }
    }

    /**
     * Drops the temporary schema.
     */
    protected function tearDown(): void
    {
        $this->schema?->drop();
    }

    /**
     * Chevo rows take the chim name, a row with a chim twin goes, other rows stay, and a second run changes nothing.
     */
    public function testRenamesChevoRowsOnceAndKeepsTheRest(): void
    {
        $connection = $this->schema->connection;
        self::assertSame(0, LegacyMigrationNames::count($connection), 'No migration table yet.');

        $connection->executeStatement(
            'CREATE TABLE doctrine_migration_versions (version VARCHAR(191) PRIMARY KEY, executed_at TIMESTAMP(0), execution_time INT)'
        );
        foreach (['Chevo\\Migrations\\Version1', 'Chevo\\Migrations\\Version2', 'Chim\\Migrations\\Version2', 'Other\\Version3'] as $version) {
            $connection->insert('doctrine_migration_versions', ['version' => $version, 'execution_time' => 1]);
        }

        self::assertSame(2, LegacyMigrationNames::count($connection));
        self::assertSame(1, LegacyMigrationNames::rename($connection));
        self::assertSame(0, LegacyMigrationNames::count($connection));
        self::assertSame(0, LegacyMigrationNames::rename($connection));
        self::assertSame(
            ['Chim\\Migrations\\Version1', 'Chim\\Migrations\\Version2', 'Other\\Version3'],
            $connection->fetchFirstColumn('SELECT version FROM doctrine_migration_versions ORDER BY version')
        );
    }
}

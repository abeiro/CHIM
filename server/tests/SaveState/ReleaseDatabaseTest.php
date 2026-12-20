<?php

/** Exercise the install and update entry point in a disposable PostgreSQL schema. */
declare(strict_types=1);

namespace Chim\Tests\SaveState;

use Chim\Core\DbManager\ReleaseDatabase;
use Chim\Managers\ServerStatus\ServerStatus;
use Chim\Tests\SaveState\Support\PostgresTestSchema;
use PHPUnit\Framework\TestCase;
use RuntimeException;

final class ReleaseDatabaseTest extends TestCase
{
    public function testInstallAndRepeatReconcileOnlyShippedBiographies(): void
    {
        $fixture = PostgresTestSchema::createEmpty();
        $db = $fixture->connection;
        try {
            self::assertCount(count(ReleaseDatabase::versions()), ServerStatus::runPendingMigrations());
            ReleaseDatabase::checkHistory($db, true);
            $stock = $db->fetchAssociative('SELECT plugin, refid, npc_name FROM core_npc_biography_stock ORDER BY npc_name LIMIT 1');
            $db->executeStatement("UPDATE core_npc_biography_stock SET plugin = 'moved.esp' WHERE npc_name = ?", [$stock['npc_name']]);
            $db->executeStatement("INSERT INTO core_npc_biography_name (npc_name) VALUES ('obsolete')");
            $db->executeStatement("INSERT INTO core_profiles (label) VALUES ('My profile')");

            self::assertSame([], ServerStatus::runPendingMigrations());
            self::assertSame($stock, $db->fetchAssociative(
                'SELECT plugin, refid, npc_name FROM core_npc_biography_stock WHERE npc_name = ?', [$stock['npc_name']]
            ));
            self::assertFalse($db->fetchOne("SELECT 1 FROM core_npc_biography_name WHERE npc_name = 'obsolete'"));
            self::assertSame(1, $db->fetchOne("SELECT count(*) FROM core_profiles WHERE label = 'My profile'"));

            $db->executeStatement('DROP INDEX core_memory_fts_idx');
            $db->executeStatement("INSERT INTO core_npc_biography_name (npc_name) VALUES ('obsolete')");
            try {
                ServerStatus::runPendingMigrations();
                self::fail('An incomplete schema must roll back the content refresh.');
            } catch (RuntimeException $error) {
                self::assertStringContainsString('required defaults', $error->getMessage());
            }
            self::assertSame(1, $db->fetchOne("SELECT 1 FROM core_npc_biography_name WHERE npc_name = 'obsolete'"));
        } finally {
            $fixture->drop();
        }
    }

    public function testUnknownHistoryIsRejectedBeforeChangingTheSchema(): void
    {
        $fixture = PostgresTestSchema::createEmpty();
        try {
            $fixture->connection->executeStatement('CREATE TABLE doctrine_migration_versions (version text PRIMARY KEY)');
            $fixture->connection->insert('doctrine_migration_versions', ['version' => 'development']);
            $this->expectExceptionMessage('Unsupported CHIM database history');
            ServerStatus::runPendingMigrations();
        } finally {
            $fixture->drop();
        }
    }
}

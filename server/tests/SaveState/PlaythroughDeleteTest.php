<?php

/**
 * Guards the save delete (PlaythroughDeleteDAO): every playthrough table is covered, and a delete leaves nothing behind.
 *
 * The coverage check needs no database. It reads every Doctrine mapping and every migration that creates a table with
 * a playthrough_id column, or adds one, and fails when such a table is missing from KNOWN_TABLES, so a new
 * playthrough table is reviewed for the delete before it ships. Names the scan finds that hold no playthrough rows
 * any more are listed in RETIRED_TABLES. The delete check runs on the PostgreSQL test database (CHEVO_TEST_DATABASE_URL) and is skipped
 * without one: it refuses the active save and a wrong confirmation, then deletes an inactive save and checks that no
 * row of it is left in any playthrough table while the active save keeps its rows.
 */
declare(strict_types=1);

namespace Chevo\Tests\SaveState;

use Chevo\Core\DbManager\Dao\PlaythroughDeleteDAO;
use Chevo\Tests\SaveState\Support\PostgresTestSchema;
use Doctrine\DBAL\DriverManager;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\ORMSetup;
use PHPUnit\Framework\TestCase;
use Psr\Log\NullLogger;

final class PlaythroughDeleteTest extends TestCase
{
    private const ACTIVE = '0f8e6b9a-2c41-4d1e-9b7a-5c3d2e1f0a9b';
    private const INACTIVE = '1a2b3c4d-5e6f-4a1b-8c2d-3e4f5a6b7c8d';

    /**
     * Names the migration scan finds that hold no playthrough rows on a migrated database: tables a later migration
     * dropped (some in a loop the scan cannot follow) and core_physical_observation, whose scanned statement reaches
     * past its own columns. Checked against a fully migrated database on 2026-12-08. Old migrations never change, so
     * this list only grows when a migration drops a playthrough table.
     */
    private const RETIRED_TABLES = [
        'core_actor_assignment', 'core_actor_binding', 'core_bgl_diary', 'core_book_read', 'core_context_ingest_receipt',
        'core_conversation', 'core_conversation_chain', 'core_conversation_member', 'core_conversation_operation',
        'core_npc_activation_pref', 'core_npc_actor_history', 'core_persona', 'core_persona_history',
        'core_physical_observation', 'core_player_membership_history', 'core_registration_operation',
        'core_requested_diary', 'core_save_operation', 'core_wait_diary',
    ];

    // The migrations the delete check runs on top of the test schema: the edit audit, then its 'save' entity.
    private const AUDIT_MIGRATIONS = ['Version20261204090000', 'Version20261208213000'];

    private const MIGRATIONS = __DIR__ . '/../../core/dbmanager/migrations';

    private ?PostgresTestSchema $schema = null;

    protected function tearDown(): void
    {
        $this->schema?->drop();
        $this->schema = null;
    }

    /**
     * Every mapped or migrated table with a playthrough_id column is in KNOWN_TABLES, and nothing else is.
     */
    public function testEveryPlaythroughTableIsCoveredByTheDelete(): void
    {
        $found = array_unique(array_merge($this->mappedPlaythroughTables(), $this->migratedPlaythroughTables()));
        $found = array_values(array_diff($found, ['core_playthrough'], self::RETIRED_TABLES));
        sort($found);
        $known = PlaythroughDeleteDAO::KNOWN_TABLES;
        sort($known);

        $this->assertSame([], array_values(array_diff($found, $known)),
            'These tables have a playthrough_id column but are not in PlaythroughDeleteDAO::KNOWN_TABLES. '
            . 'Check that deleting a save should delete their rows, then add them.');
        $this->assertSame([], array_values(array_diff($known, $found)),
            'These KNOWN_TABLES entries are not created by any mapping or migration; remove them.');
        $this->assertSame(array_values(array_unique(PlaythroughDeleteDAO::KNOWN_TABLES)), PlaythroughDeleteDAO::KNOWN_TABLES);
        $this->assertSame([], array_values(array_intersect(self::RETIRED_TABLES, $known)), 'A table cannot be both known and retired.');
    }

    /**
     * The delete refuses the active save and a wrong confirmation, then removes every row of the inactive one.
     */
    public function testDeleteRemovesEveryRowOfTheInactiveSaveOnly(): void
    {
        $this->schema = PostgresTestSchema::create();
        $db = $this->schema->connection;
        $this->runMigrations(self::AUDIT_MIGRATIONS);
        foreach ([self::ACTIVE => 'true', self::INACTIVE => 'false'] as $playthrough => $active) {
            $db->executeStatement(
                "INSERT INTO core_playthrough (playthrough_id, active, created_at, updated_at) VALUES (:id, {$active}, NOW(), NOW())",
                ['id' => $playthrough]
            );
            foreach ([10000000, 20000000] as $gamets) {
                $event = (int) $db->fetchOne(
                    'INSERT INTO core_context_event (playthrough_id, event_type, gamets, gametm, recorded_at, dialogue_status, '
                    . "characters_present, party, payload, context_metadata, updated_at) VALUES (:p, 'dialogue', :g, 1, NOW(), "
                    . "'complete', '[]'::jsonb, '[]'::jsonb, '{}'::jsonb, '{}'::jsonb, NOW()) RETURNING id",
                    ['p' => $playthrough, 'g' => $gamets]
                );
            }
            $db->executeStatement(
                'INSERT INTO core_memory (playthrough_id, gamets, gametm, from_gamets, source_type, source_key, source_id_from, episode, '
                . "character_ids, text, tags, emotion, importance, memory_type, created_at) VALUES (:p, 20000000, 2, 10000000, 'context', "
                . "'delete-guard', :e, 1, '[]'::jsonb, 'Remembered.', '', '', 0.5, 'experience', NOW())",
                ['p' => $playthrough, 'e' => $event]
            );
            $db->executeStatement('INSERT INTO core_save_point (playthrough_id, gamets, created_at) VALUES (:p, 20000000, NOW())', ['p' => $playthrough]);
            $db->executeStatement(
                "INSERT INTO core_edit_audit (playthrough_id, channel, action, entity) VALUES (:p, 'web', 'event.delete', 'event')",
                ['p' => $playthrough]
            );
        }

        $tables = PlaythroughDeleteDAO::tables($db);
        $this->assertNotContains('core_playthrough', $tables);
        $this->assertSame([], array_values(array_diff($tables, PlaythroughDeleteDAO::KNOWN_TABLES)),
            'The test schema has playthrough tables missing from KNOWN_TABLES.');
        $position = array_flip($tables);
        foreach ($db->fetchAllAssociative(
            'SELECT child.relname AS child, parent.relname AS parent FROM pg_constraint k '
            . 'JOIN pg_class child ON child.oid = k.conrelid JOIN pg_class parent ON parent.oid = k.confrelid '
            . "WHERE k.contype = 'f' AND k.conrelid <> k.confrelid AND child.relnamespace = current_schema()::regnamespace"
        ) as $edge) {
            if (isset($position[$edge['child']], $position[$edge['parent']])) {
                $this->assertLessThan($position[$edge['parent']], $position[$edge['child']], "{$edge['child']} must be emptied before {$edge['parent']}.");
            }
        }

        $listed = PlaythroughDeleteDAO::inactive();
        $this->assertCount(1, $listed);
        $this->assertSame(self::INACTIVE, $listed[0]['playthrough_id']);
        $this->assertSame('Save 1a2b3c4d', $listed[0]['label']);
        $this->assertSame([2, 1, 1], [$listed[0]['events'], $listed[0]['memories'], $listed[0]['save_points']]);

        $this->assertSame(['outcome' => 'rejected', 'reason' => 'active'], PlaythroughDeleteDAO::delete(self::ACTIVE, '0f8e6b9a'));
        $this->assertSame(['outcome' => 'rejected', 'reason' => 'confirm_mismatch'], PlaythroughDeleteDAO::check(self::INACTIVE, '0f8e6b9a'));
        $this->assertSame(['outcome' => 'rejected', 'reason' => 'confirm_mismatch'], PlaythroughDeleteDAO::delete(self::INACTIVE, 'nope'));
        $this->assertSame('accepted', PlaythroughDeleteDAO::check(self::INACTIVE, ' 1A2B3C4D ')['outcome']);

        $result = PlaythroughDeleteDAO::delete(self::INACTIVE, '1a2b3c4d', '127.0.0.1');
        $this->assertSame('accepted', $result['outcome']);
        $this->assertSame([], $result['unlisted']);
        $this->assertSame(1, $result['tables']['core_playthrough']);
        $this->assertSame(2, $result['tables']['core_context_event']);
        $this->assertSame(1, $result['tables']['core_memory']);
        foreach ($tables as $table) {
            $this->assertSame(0, (int) $db->fetchOne("SELECT COUNT(*) FROM {$table} WHERE playthrough_id = :p", ['p' => self::INACTIVE]), "{$table} kept rows of the deleted save.");
        }
        $this->assertFalse($db->fetchOne('SELECT 1 FROM core_playthrough WHERE playthrough_id = :p', ['p' => self::INACTIVE]));
        $this->assertSame(2, (int) $db->fetchOne('SELECT COUNT(*) FROM core_context_event WHERE playthrough_id = :p', ['p' => self::ACTIVE]));
        $this->assertSame(1, (int) $db->fetchOne('SELECT COUNT(*) FROM core_memory WHERE playthrough_id = :p', ['p' => self::ACTIVE]));
        $audit = $db->fetchAssociative("SELECT * FROM core_edit_audit WHERE entity = 'save'");
        $this->assertSame(self::ACTIVE, $audit['playthrough_id']);
        $this->assertSame('save.delete', $audit['action']);
        $this->assertSame([self::INACTIVE], json_decode($audit['entity_ids'], true));
        $this->assertSame(['outcome' => 'rejected', 'reason' => 'not_found'], PlaythroughDeleteDAO::delete(self::INACTIVE, '1a2b3c4d'));
    }

    /**
     * The tables whose Doctrine mapping has a playthrough_id column.
     *
     * @return list<string>
     */
    private function mappedPlaythroughTables(): array
    {
        $configuration = ORMSetup::createAttributeMetadataConfiguration([__DIR__ . '/../../core/entities/base'], true);
        $configuration->enableNativeLazyObjects(true);
        // The metadata is read without connecting: the server version is given, so DBAL never connects to detect the platform.
        $manager = new EntityManager(DriverManager::getConnection(['driver' => 'pdo_pgsql', 'serverVersion' => '17'], $configuration), $configuration);
        $tables = [];
        foreach ($manager->getMetadataFactory()->getAllMetadata() as $metadata) {
            if ($metadata->isMappedSuperclass || $metadata->isEmbeddedClass) {
                continue;
            }
            $columns = $metadata->getColumnNames();
            foreach ($metadata->getAssociationMappings() as $association) {
                foreach ($association['joinColumns'] ?? [] as $join) {
                    $columns[] = $join['name'];
                }
            }
            if (in_array('playthrough_id', $columns, true)) {
                $tables[] = $metadata->getTableName();
            }
        }

        return $tables;
    }

    /**
     * The tables a migration creates with a playthrough_id column, or adds one to.
     *
     * @return list<string>
     */
    private function migratedPlaythroughTables(): array
    {
        $tables = [];
        foreach (glob(self::MIGRATIONS . '/Version*.php') ?: [] as $file) {
            $source = (string) file_get_contents($file);
            preg_match_all('/CREATE TABLE (?:IF NOT EXISTS )?(?:public\.)?([a-z_]+)\s*\((.*?)(?:\)\s*[\'"]\s*\)|\n\s*\)\s*(?:SQL|;))/s', $source, $creates, PREG_SET_ORDER);
            foreach ($creates as $create) {
                if (str_contains($create[2], 'playthrough_id')) {
                    $tables[] = $create[1];
                }
            }
            preg_match_all('/ALTER TABLE (?:IF EXISTS )?(?:public\.)?([a-z_]+)[^;\n]*ADD COLUMN (?:IF NOT EXISTS )?playthrough_id/', $source, $alters);
            array_push($tables, ...$alters[1]);
        }

        // Version20261222090000 renames the core_extension tables created above to core_plugin.
        return array_map(static fn (string $table): string => str_replace('core_extension', 'core_plugin', $table), $tables);
    }

    /**
     * Runs the named migrations' own SQL on the test schema, in order.
     *
     * Each transactional migration runs in its own transaction, as the migrations tool runs it,
     * because LOCK TABLE and similar statements fail outside one.
     *
     * @param list<string> $versions
     */
    private function runMigrations(array $versions): void
    {
        $connection = $this->schema->connection;
        foreach ($versions as $version) {
            require_once self::MIGRATIONS . "/{$version}.php";
            $class = "Chevo\\Migrations\\{$version}";
            $migration = new $class($connection, new NullLogger());
            $run = static function () use ($connection, $migration): void {
                $migration->up(new Schema());
                foreach ($migration->getSql() as $query) {
                    $connection->executeStatement($query->getStatement(), $query->getParameters(), $query->getTypes());
                }
            };
            if ($migration->isTransactional()) {
                $connection->transactional($run);
            } else {
                $run();
            }
        }
    }
}

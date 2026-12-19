<?php

declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Lets playthrough copies and their recovery rows hold version 2 documents.
 *
 * A version 2 copy adds the playthrough's story rows under "tables" (an object of table name => rows) and the player's
 * own text under "player" to the version 1 runtime, history and save points. The payload check of both tables is
 * replaced by one that accepts version 1 as before and version 2 with those two objects. Running it again changes
 * nothing; existing copies stay valid.
 */
final class Version20270302090000 extends AbstractMigration
{
    private const TABLES = ['core_playthrough_copy', 'core_playthrough_copy_recovery'];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Accept version 2 playthrough copies with story tables';
    }

    /**
     * Replaces the payload check of both copy tables with one that also accepts version 2.
     */
    public function up(Schema $schema): void
    {
        foreach (self::TABLES as $table) {
            $this->addSql("ALTER TABLE {$table} DROP CONSTRAINT IF EXISTS {$table}_payload");
            $this->addSql(
                "ALTER TABLE {$table} ADD CONSTRAINT {$table}_payload CHECK (("
                . "jsonb_typeof(payload) = 'object' "
                . "AND payload->>'playthrough_id' = playthrough_id::text "
                . "AND jsonb_typeof(payload->'runtime') = 'array' "
                . "AND jsonb_typeof(payload->'history') = 'array' "
                . "AND jsonb_typeof(payload->'save_points') = 'array' "
                . "AND (payload->>'version' = '1' OR (payload->>'version' = '2' "
                . "AND jsonb_typeof(payload->'tables') = 'object' AND jsonb_typeof(payload->'player') = 'object'))) IS TRUE)"
            );
        }
    }

    /**
     * Puts back the version 1 check; fails while a version 2 copy is stored.
     */
    public function down(Schema $schema): void
    {
        foreach (self::TABLES as $table) {
            $this->addSql("ALTER TABLE {$table} DROP CONSTRAINT IF EXISTS {$table}_payload");
            $this->addSql(
                "ALTER TABLE {$table} ADD CONSTRAINT {$table}_payload CHECK (("
                . "jsonb_typeof(payload) = 'object' "
                . "AND payload->>'version' = '1' "
                . "AND payload->>'playthrough_id' = playthrough_id::text "
                . "AND jsonb_typeof(payload->'runtime') = 'array' "
                . "AND jsonb_typeof(payload->'history') = 'array' "
                . "AND jsonb_typeof(payload->'save_points') = 'array') IS TRUE)"
            );
        }
    }
}

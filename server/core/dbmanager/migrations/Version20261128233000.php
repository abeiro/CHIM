<?php

/**
 * Stores one immutable NPC runtime copy per row, addressed by a server UUID.
 *
 * The payload is the document PlaythroughDAO::copyNpcRuntime writes. Clients
 * never send or receive it. A trigger refuses UPDATE, so a stored copy cannot
 * be edited in place. Deleting the playthrough removes its copies; this route
 * has no delete of its own. Running the migration again changes nothing further.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128233000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_playthrough_copy for immutable server-stored NPC runtime copies';
    }

    /**
     * Creates the copy table, its playthrough foreign key and the update refusal.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_playthrough_copy ('
            . 'copy_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'label TEXT NOT NULL, '
            . 'payload JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_playthrough_copy_pkey PRIMARY KEY (copy_id), '
            . 'CONSTRAINT core_playthrough_copy_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_playthrough_copy_label CHECK (char_length(label) BETWEEN 1 AND 128), '
            . 'CONSTRAINT core_playthrough_copy_payload CHECK (('
            . "jsonb_typeof(payload) = 'object' "
            . "AND payload->>'version' = '1' "
            . "AND payload->>'playthrough_id' = playthrough_id::text "
            . "AND jsonb_typeof(payload->'runtime') = 'array' "
            . "AND jsonb_typeof(payload->'history') = 'array' "
            . "AND jsonb_typeof(payload->'save_points') = 'array') IS TRUE)"
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_playthrough_copy_playthrough_idx '
            . 'ON core_playthrough_copy (playthrough_id)'
        );
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_playthrough_copy_refuse_update() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . "BEGIN RAISE EXCEPTION '% rows are immutable', TG_TABLE_NAME USING ERRCODE = 'restrict_violation'; END $$"
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_playthrough_copy_immutable ON core_playthrough_copy');
        $this->addSql(
            'CREATE TRIGGER core_playthrough_copy_immutable BEFORE UPDATE ON core_playthrough_copy '
            . 'FOR EACH ROW EXECUTE FUNCTION core_playthrough_copy_refuse_update()'
        );
    }

    /**
     * Refuses a rollback that would delete stored copies.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Stored NPC runtime copies are not deleted by a rollback.');
    }
}

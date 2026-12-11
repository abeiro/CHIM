<?php

/**
 * Keeps a reviewed cleanup of named NPC runtime copies, and the copies themselves, until a person puts them back.
 *
 * core_playthrough_copy still cascades away with its playthrough. A cleaned copy
 * is moved to core_playthrough_copy_recovery, which has no playthrough foreign
 * key, so that cascade does not delete it. The preview names the exact copy
 * ids, expires, and is kept after it is used or expires; nothing in this
 * migration deletes a preview, a recovered archive, or a playthrough. Running
 * it again changes nothing further.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128234500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Keep cleaned NPC runtime copies for manual recovery, with a single-use cleanup preview';
    }

    /**
     * Creates the recovery archive and the durable cleanup preview.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_playthrough_copy_recovery ('
            . 'copy_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'label TEXT NOT NULL, '
            . 'payload JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'deleted_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'CONSTRAINT core_playthrough_copy_recovery_pkey PRIMARY KEY (copy_id), '
            . 'CONSTRAINT core_playthrough_copy_recovery_label CHECK (char_length(label) BETWEEN 1 AND 128), '
            . 'CONSTRAINT core_playthrough_copy_recovery_payload CHECK (('
            . "jsonb_typeof(payload) = 'object' "
            . "AND payload->>'version' = '1' "
            . "AND payload->>'playthrough_id' = playthrough_id::text "
            . "AND jsonb_typeof(payload->'runtime') = 'array' "
            . "AND jsonb_typeof(payload->'history') = 'array' "
            . "AND jsonb_typeof(payload->'save_points') = 'array') IS TRUE)"
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_playthrough_copy_recovery_deleted_idx '
            . 'ON core_playthrough_copy_recovery (deleted_at, copy_id)'
        );
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_playthrough_copy_refuse_update() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . "BEGIN RAISE EXCEPTION '% rows are immutable', TG_TABLE_NAME USING ERRCODE = 'restrict_violation'; END $$"
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_playthrough_copy_recovery_immutable ON core_playthrough_copy_recovery');
        $this->addSql(
            'CREATE TRIGGER core_playthrough_copy_recovery_immutable BEFORE UPDATE ON core_playthrough_copy_recovery '
            . 'FOR EACH ROW EXECUTE FUNCTION core_playthrough_copy_refuse_update()'
        );

        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_playthrough_copy_cleanup_preview ('
            . 'preview_token UUID NOT NULL, '
            . 'copy_ids JSONB NOT NULL, '
            . 'expires_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'consumed_at TIMESTAMP(6) WITH TIME ZONE, '
            . 'outcome JSONB, '
            . 'CONSTRAINT core_playthrough_copy_cleanup_preview_pkey PRIMARY KEY (preview_token), '
            . 'CONSTRAINT core_playthrough_copy_cleanup_preview_ids CHECK ('
            . "jsonb_typeof(copy_ids) = 'array' AND jsonb_array_length(copy_ids) BETWEEN 1 AND 50), "
            . 'CONSTRAINT core_playthrough_copy_cleanup_preview_outcome CHECK ('
            . '(consumed_at IS NULL) = (outcome IS NULL))'
            . ')'
        );
        $this->addSql(<<<'SQL'
            CREATE OR REPLACE FUNCTION core_playthrough_copy_cleanup_preview_ids() RETURNS trigger
            LANGUAGE plpgsql AS $body$
            BEGIN
                IF jsonb_typeof(NEW.copy_ids) <> 'array'
                   OR jsonb_array_length(NEW.copy_ids) < 1
                   OR jsonb_array_length(NEW.copy_ids) > 50
                   OR jsonb_array_length(NEW.copy_ids) <> (
                        SELECT count(DISTINCT value) FROM jsonb_array_elements_text(NEW.copy_ids)
                   )
                   OR EXISTS (
                        SELECT 1 FROM jsonb_array_elements_text(NEW.copy_ids) AS ids(value)
                        WHERE value !~ '^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$'
                   )
                THEN
                    RAISE EXCEPTION '% preview must name 1 to 50 distinct copy ids', TG_TABLE_NAME
                        USING ERRCODE = 'check_violation';
                END IF;
                RETURN NEW;
            END
            $body$
            SQL);
        $this->addSql(
            'DROP TRIGGER IF EXISTS core_playthrough_copy_cleanup_preview_ids ON core_playthrough_copy_cleanup_preview'
        );
        $this->addSql(
            'CREATE TRIGGER core_playthrough_copy_cleanup_preview_ids BEFORE INSERT '
            . 'ON core_playthrough_copy_cleanup_preview FOR EACH ROW '
            . 'EXECUTE FUNCTION core_playthrough_copy_cleanup_preview_ids()'
        );
        $this->addSql(<<<'SQL'
            CREATE OR REPLACE FUNCTION core_playthrough_copy_cleanup_preview_consume() RETURNS trigger
            LANGUAGE plpgsql AS $body$
            BEGIN
                IF NEW.preview_token IS DISTINCT FROM OLD.preview_token
                   OR NEW.copy_ids IS DISTINCT FROM OLD.copy_ids
                   OR NEW.expires_at IS DISTINCT FROM OLD.expires_at
                   OR OLD.consumed_at IS NOT NULL
                   OR NEW.consumed_at IS NULL
                   OR NEW.outcome IS NULL
                THEN
                    RAISE EXCEPTION '% preview is single-use and its copy ids are immutable', TG_TABLE_NAME
                        USING ERRCODE = 'restrict_violation';
                END IF;
                RETURN NEW;
            END
            $body$
            SQL);
        $this->addSql(
            'DROP TRIGGER IF EXISTS core_playthrough_copy_cleanup_preview_consume ON core_playthrough_copy_cleanup_preview'
        );
        $this->addSql(
            'CREATE TRIGGER core_playthrough_copy_cleanup_preview_consume BEFORE UPDATE '
            . 'ON core_playthrough_copy_cleanup_preview FOR EACH ROW '
            . 'EXECUTE FUNCTION core_playthrough_copy_cleanup_preview_consume()'
        );
        $this->addSql(<<<'SQL'
            CREATE OR REPLACE FUNCTION core_playthrough_copy_cleanup_preview_keep() RETURNS trigger
            LANGUAGE plpgsql AS $body$
            BEGIN
                RAISE EXCEPTION '% previews are kept', TG_TABLE_NAME USING ERRCODE = 'restrict_violation';
            END
            $body$
            SQL);
        $this->addSql(
            'DROP TRIGGER IF EXISTS core_playthrough_copy_cleanup_preview_keep ON core_playthrough_copy_cleanup_preview'
        );
        $this->addSql(
            'CREATE TRIGGER core_playthrough_copy_cleanup_preview_keep BEFORE DELETE '
            . 'ON core_playthrough_copy_cleanup_preview FOR EACH ROW '
            . 'EXECUTE FUNCTION core_playthrough_copy_cleanup_preview_keep()'
        );
    }

    /**
     * Refuses a rollback that would drop cleaned copies or the record of a cleanup.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Cleaned NPC runtime copies and their cleanup previews are not deleted by a rollback.'
        );
    }
}

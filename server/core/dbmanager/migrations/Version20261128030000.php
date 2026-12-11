<?php

/**
 * Stores offline ordinary narrator edits until the game's next checkpoint sync.
 *
 * One row is one narrator of one playthrough: a stable narrator id, the revision
 * the editor last saved, and the authored settings. Those settings are only the
 * six base fields plus read_all_history. Dialogue history is not stored here.
 * imported_revision is set when the first confirmed sync copied the narrator off
 * a branch, and stays null when the editor created it. At most 32 rows exist
 * per playthrough, the same cap a checkpoint manifest already uses. Field revisions
 * record which values were explicitly changed so a sync preserves unrelated game edits.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128030000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Store offline ordinary narrator settings by playthrough, narrator and revision';
    }

    /**
     * Creates the authored-narrator table with per-field revisions.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_narrator_authored ('
            . 'playthrough_id UUID NOT NULL, '
            . 'narrator_id UUID NOT NULL, '
            . 'revision INTEGER NOT NULL, '
            . 'imported_revision INTEGER, '
            . 'settings JSONB NOT NULL, '
            . "field_revisions JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . "CHECK (jsonb_typeof(field_revisions) = 'object'), "
            . 'CONSTRAINT core_narrator_authored_pkey PRIMARY KEY (playthrough_id, narrator_id), '
            . 'CONSTRAINT core_narrator_authored_revision CHECK (revision >= 1 AND revision <= 2147483647), '
            . 'CONSTRAINT core_narrator_authored_import CHECK (imported_revision IS NULL OR (imported_revision >= 1 AND imported_revision <= revision)), '
            . 'CONSTRAINT core_narrator_authored_settings_shape CHECK ('
            . "jsonb_typeof(settings) = 'object' "
            . "AND (settings - ARRAY['name', 'personality', 'background', 'style', 'voice', 'profile_id', 'read_all_history']) = '{}'::jsonb "
            . "AND jsonb_exists_all(settings, ARRAY['name', 'personality', 'background', 'style', 'voice', 'profile_id', 'read_all_history']) "
            . "AND jsonb_typeof(settings->'name') = 'string' AND octet_length(settings->>'name') BETWEEN 1 AND 120 "
            . "AND jsonb_typeof(settings->'personality') = 'string' AND octet_length(settings->>'personality') <= 4000 "
            . "AND jsonb_typeof(settings->'background') = 'string' AND octet_length(settings->>'background') <= 8000 "
            . "AND jsonb_typeof(settings->'style') = 'string' AND octet_length(settings->>'style') <= 4000 "
            . "AND jsonb_typeof(settings->'voice') = 'string' AND octet_length(settings->>'voice') <= 256 "
            . "AND jsonb_typeof(settings->'read_all_history') = 'boolean' "
            . "AND (jsonb_typeof(settings->'profile_id') = 'null' OR ("
            . "jsonb_typeof(settings->'profile_id') = 'number' "
            . "AND (settings->>'profile_id') ~ '^[1-9][0-9]{0,9}$' "
            . "AND (settings->>'profile_id')::numeric <= 2147483647"
            . '))), '
            . 'CONSTRAINT core_narrator_authored_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_narrator_authored_limit() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . 'BEGIN '
            . 'IF (SELECT COUNT(*) FROM core_narrator_authored WHERE playthrough_id = NEW.playthrough_id) >= 32 THEN '
            . "RAISE EXCEPTION 'narrator limit' USING ERRCODE = 'check_violation'; "
            . 'END IF; '
            . 'RETURN NEW; '
            . 'END $$'
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_narrator_authored_limit ON core_narrator_authored');
        $this->addSql(
            'CREATE TRIGGER core_narrator_authored_limit BEFORE INSERT ON core_narrator_authored '
            . 'FOR EACH ROW EXECUTE FUNCTION core_narrator_authored_limit()'
        );
    }

    /**
     * Removes the authored narrator rows and the limit.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TRIGGER IF EXISTS core_narrator_authored_limit ON core_narrator_authored');
        $this->addSql('DROP FUNCTION IF EXISTS core_narrator_authored_limit()');
        $this->addSql('DROP TABLE IF EXISTS core_narrator_authored');
    }
}

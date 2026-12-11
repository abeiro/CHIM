<?php

/**
 * Adds the standing consent and the entries of automatic NPC diaries written after a finished wait (managers/Diary/WAIT.md).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125190000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_wait_diary_consent, core_wait_diary and core_wait_diary_job for automatic NPC diaries after a wait';
    }

    /**
     * Creates the consent, entry and job tables, their indexes and the consent triggers; running it again changes nothing.
     *
     * A consent row exists only while the player's standing consent for one
     * author of one playthrough holds; revoking it deletes the row. It names
     * the destination it was given for by digest, and keeps the label and
     * host the player saw. An entry row is the one attempt for one author and
     * one wait: "running" while its call is out, then "written" or "failed".
     * It goes with the wait event and with the event of its newest line, so
     * loading a save from before the wait deletes it even when every line
     * survives. consent_id says which grant allowed it.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_wait_diary_consent ('
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'consent_id UUID NOT NULL, '
            . 'connector_id INTEGER NOT NULL, '
            . 'destination_digest CHAR(64) NOT NULL, '
            . 'displayed_label TEXT DEFAULT NULL, '
            . 'displayed_host TEXT DEFAULT NULL, '
            . 'granted_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (playthrough_id, character_id), '
            . 'CONSTRAINT core_wait_diary_consent_id_key UNIQUE (consent_id), '
            . "CONSTRAINT core_wait_diary_consent_digest CHECK (destination_digest ~ '^[0-9a-f]{64}$'), "
            . 'CONSTRAINT core_wait_diary_consent_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_wait_diary_consent_character_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_wait_diary_consent_connector_fk FOREIGN KEY (connector_id) '
            . 'REFERENCES core_llm_connector (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_wait_diary ('
            . 'id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'wait_id UUID NOT NULL, '
            . 'wait_event_id BIGINT NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . "provenance TEXT NOT NULL DEFAULT 'after_wait', "
            . 'consent_id UUID NOT NULL, '
            . 'destination_digest CHAR(64) NOT NULL, '
            . 'connector_id INTEGER DEFAULT NULL, '
            . 'status TEXT NOT NULL, '
            . 'source_digest CHAR(64) NOT NULL, '
            . 'source_event_ids JSONB NOT NULL, '
            . 'source_count INTEGER NOT NULL, '
            . 'last_event_id BIGINT NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'gametm BIGINT NOT NULL, '
            . 'text TEXT DEFAULT NULL, '
            . 'started_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'finished_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_wait_diary_wait_key UNIQUE (playthrough_id, character_id, wait_id), '
            . "CONSTRAINT core_wait_diary_provenance CHECK (provenance = 'after_wait'), "
            . "CONSTRAINT core_wait_diary_status CHECK ((status = 'running' AND text IS NULL AND finished_at IS NULL) "
            . "OR (status = 'failed' AND text IS NULL AND finished_at IS NOT NULL) "
            . "OR (status = 'written' AND text IS NOT NULL AND LENGTH(text) BETWEEN 1 AND 4000 AND finished_at IS NOT NULL)), "
            . "CONSTRAINT core_wait_diary_digests CHECK (source_digest ~ '^[0-9a-f]{64}$' AND destination_digest ~ '^[0-9a-f]{64}$'), "
            . "CONSTRAINT core_wait_diary_sources CHECK (jsonb_typeof(source_event_ids) = 'array' "
            . 'AND jsonb_array_length(source_event_ids) = source_count AND source_count BETWEEN 1 AND 30), '
            . 'CONSTRAINT core_wait_diary_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_wait_diary_character_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_wait_diary_connector_fk FOREIGN KEY (connector_id) '
            . 'REFERENCES core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_wait_diary_wait_event_fk FOREIGN KEY (wait_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_wait_diary_last_event_fk FOREIGN KEY (last_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        // One call out per author at a time, whatever the wait.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_wait_diary_running_key '
            . "ON core_wait_diary (playthrough_id, character_id) WHERE status = 'running'"
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_wait_diary_author_idx ON core_wait_diary (playthrough_id, character_id, started_at DESC)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_wait_diary_wait_event_idx ON core_wait_diary (wait_event_id)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_wait_diary_last_event_idx ON core_wait_diary (last_event_id)');
        // One job per trusted completed wait, queued by WaitIngress and done by the wait-diary worker; it goes with its wait.
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_wait_diary_job ('
            . 'wait_event_id BIGINT NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'queued_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'finished_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'outcome JSONB DEFAULT NULL, '
            . 'PRIMARY KEY (wait_event_id), '
            . 'CONSTRAINT core_wait_diary_job_done CHECK ((finished_at IS NULL) = (outcome IS NULL)), '
            . 'CONSTRAINT core_wait_diary_job_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_wait_diary_job_event_fk FOREIGN KEY (wait_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_wait_diary_job_open_idx ON core_wait_diary_job (playthrough_id, wait_event_id) WHERE finished_at IS NULL');

        // A standing consent names one author and one destination. Any change of
        // what WaitDiaries compares deletes it at once, so changing a value and
        // changing it back still needs a fresh grant. Rewriting a row with the
        // same values keeps it.
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_wait_diary_consent_spend() RETURNS trigger LANGUAGE plpgsql AS $$ BEGIN '
            . "IF TG_TABLE_NAME = 'core_llm_connector' THEN DELETE FROM core_wait_diary_consent WHERE connector_id = OLD.id; "
            . "ELSIF TG_TABLE_NAME = 'core_npc' THEN DELETE FROM core_wait_diary_consent WHERE character_id = OLD.character_id; "
            . "ELSIF TG_TABLE_NAME = 'core_profiles' THEN DELETE FROM core_wait_diary_consent c USING core_npc n "
            . 'WHERE n.character_id = c.character_id AND n.profile_id = OLD.id; END IF; '
            . 'RETURN NULL; END $$'
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_wait_diary_consent_connector ON core_llm_connector');
        $this->addSql(
            'CREATE TRIGGER core_wait_diary_consent_connector AFTER UPDATE ON core_llm_connector FOR EACH ROW '
            . 'WHEN (OLD.id IS DISTINCT FROM NEW.id OR OLD.label IS DISTINCT FROM NEW.label OR OLD.driver IS DISTINCT FROM NEW.driver '
            . 'OR OLD.url IS DISTINCT FROM NEW.url OR OLD.model IS DISTINCT FROM NEW.model OR OLD.provider IS DISTINCT FROM NEW.provider '
            . 'OR OLD.api_badge_id IS DISTINCT FROM NEW.api_badge_id) EXECUTE FUNCTION core_wait_diary_consent_spend()'
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_wait_diary_consent_author ON core_npc');
        $this->addSql(
            'CREATE TRIGGER core_wait_diary_consent_author AFTER UPDATE ON core_npc FOR EACH ROW '
            . 'WHEN (OLD.character_id IS DISTINCT FROM NEW.character_id OR OLD.canonical_name IS DISTINCT FROM NEW.canonical_name '
            . 'OR OLD.profile_id IS DISTINCT FROM NEW.profile_id) EXECUTE FUNCTION core_wait_diary_consent_spend()'
        );
        $this->addSql('DROP TRIGGER IF EXISTS core_wait_diary_consent_profile ON core_profiles');
        $this->addSql(
            'CREATE TRIGGER core_wait_diary_consent_profile AFTER UPDATE ON core_profiles FOR EACH ROW '
            . 'WHEN (OLD.id IS DISTINCT FROM NEW.id OR OLD.diary_connector_id IS DISTINCT FROM NEW.diary_connector_id) '
            . 'EXECUTE FUNCTION core_wait_diary_consent_spend()'
        );
    }

    /**
     * Drops the tables, the triggers and their function; requested diaries are not touched.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TRIGGER IF EXISTS core_wait_diary_consent_connector ON core_llm_connector');
        $this->addSql('DROP TRIGGER IF EXISTS core_wait_diary_consent_author ON core_npc');
        $this->addSql('DROP TRIGGER IF EXISTS core_wait_diary_consent_profile ON core_profiles');
        $this->addSql('DROP FUNCTION IF EXISTS core_wait_diary_consent_spend()');
        $this->addSql('DROP TABLE IF EXISTS core_wait_diary_job');
        $this->addSql('DROP TABLE IF EXISTS core_wait_diary');
        $this->addSql('DROP TABLE IF EXISTS core_wait_diary_consent');
    }
}

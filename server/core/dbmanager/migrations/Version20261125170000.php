<?php

/**
 * Adds core_requested_diary, the diary entries the player asked an NPC to write (managers/Diary/README.md).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125170000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_requested_diary for requested NPC diary entries';
    }

    /**
     * Creates the entry table, its read index and the index its event key deletes by; running it again changes nothing.
     *
     * A row is "running" while its one provider call is out and "written"
     * once its text is stored. It is kept apart from core_bgl_diary and
     * core_memory, so an entry never reaches a prompt, and it goes with its
     * playthrough or NPC. It also goes with the event of its newest line, so
     * loading an earlier save, which deletes the events after the save point,
     * deletes the entries written about them. First and last event are by
     * game time; their IDs may be in either order.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_requested_diary ('
            . 'id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'source_digest CHAR(64) NOT NULL, '
            . 'operation_id UUID NOT NULL, '
            . 'status TEXT NOT NULL, '
            . 'connector_id INTEGER DEFAULT NULL, '
            . 'source_event_ids JSONB NOT NULL, '
            . 'first_event_id BIGINT NOT NULL, '
            . 'last_event_id BIGINT NOT NULL, '
            . 'source_count INTEGER NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'gametm BIGINT NOT NULL, '
            . 'text TEXT DEFAULT NULL, '
            . 'started_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'written_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_requested_diary_source_key UNIQUE (playthrough_id, character_id, source_digest), '
            . 'CONSTRAINT core_requested_diary_operation_key UNIQUE (operation_id), '
            . "CONSTRAINT core_requested_diary_status CHECK (status IN ('running', 'written')), "
            . "CONSTRAINT core_requested_diary_text CHECK ((status = 'running' AND text IS NULL AND written_at IS NULL) "
            . "OR (status = 'written' AND text IS NOT NULL AND LENGTH(text) BETWEEN 1 AND 4000 AND written_at IS NOT NULL)), "
            . "CONSTRAINT core_requested_diary_digest CHECK (source_digest ~ '^[0-9a-f]{64}$'), "
            . "CONSTRAINT core_requested_diary_sources CHECK (jsonb_typeof(source_event_ids) = 'array' "
            . 'AND jsonb_array_length(source_event_ids) = source_count AND source_count BETWEEN 1 AND 30), '
            . 'CONSTRAINT core_requested_diary_time CHECK (gamets >= 0 AND gametm >= 0), '
            . 'CONSTRAINT core_requested_diary_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_requested_diary_character_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_requested_diary_connector_fk FOREIGN KEY (connector_id) '
            . 'REFERENCES core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_requested_diary_last_event_fk FOREIGN KEY (last_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_requested_diary_last_event_idx ON core_requested_diary (last_event_id)');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_requested_diary_read_idx '
            . 'ON core_requested_diary (playthrough_id, character_id, status, gamets DESC, gametm DESC, id DESC)'
        );
    }

    /**
     * Drops the entry table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_requested_diary');
    }
}

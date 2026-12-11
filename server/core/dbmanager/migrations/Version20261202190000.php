<?php

/**
 * Keeps every NPC diary entry in one table, core_npc_diary.
 *
 * Entries the player asks for (core_requested_diary), the automatic entries
 * written after a wait or a sleep (core_wait_diary) and the entries an NPC
 * writes in Background Life (core_bgl_diary) become rows of core_npc_diary,
 * told apart by source: requested, after_wait, after_sleep or background_life.
 * Each source keeps its own rules as CHECK constraints and partial unique
 * indexes, so a request is still one claim per set of lines, a wait still one
 * attempt per wait and author, and a Background Life entry is always written.
 *
 * Background Life entries keep their IDs, so the memories that point at them
 * (core_memory source_key) stay valid; their source_type becomes npc_diary.
 * Requested and automatic entries get new IDs. A Background Life row whose
 * playthrough or NPC no longer exists has no owner and is not copied. The three
 * old tables are dropped afterwards. The player's own diary (core_player_diary)
 * and the wait consent and job tables are unchanged.
 *
 * When the timeline archive (Version20261202090000) is installed, the new table
 * gets its trigger, as the three old tables had. Rows already archived keep the
 * table name they were archived from.
 *
 * Running it again changes nothing: the copy runs only while an old table exists.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202190000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Keep requested, wait/sleep and Background Life NPC diary entries in one table, core_npc_diary';
    }

    /**
     * Creates core_npc_diary, copies the three old tables into it, moves diary memories to npc_diary and drops the old tables.
     */
    public function up(Schema $schema): void
    {
        $hex = "~ '^[0-9a-f]{64}$'";
        $sources = "jsonb_typeof(source_event_ids) = 'array' AND jsonb_array_length(source_event_ids) = source_count AND source_count BETWEEN 1 AND 30";
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_npc_diary ('
            . 'id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'source TEXT NOT NULL, '
            . 'status TEXT NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'gametm BIGINT NOT NULL DEFAULT 0, '
            . 'text TEXT DEFAULT NULL, '
            . 'location_id BIGINT DEFAULT NULL, '
            . 'run_id BIGINT DEFAULT NULL, '
            . 'connector_id INTEGER DEFAULT NULL, '
            . 'operation_id UUID DEFAULT NULL, '
            . 'wait_id UUID DEFAULT NULL, '
            . 'wait_event_id BIGINT DEFAULT NULL, '
            . 'session_id UUID DEFAULT NULL, '
            . 'consent_id UUID DEFAULT NULL, '
            . 'destination_digest CHAR(64) DEFAULT NULL, '
            . 'source_digest CHAR(64) DEFAULT NULL, '
            . 'source_event_ids JSONB DEFAULT NULL, '
            . 'source_count INTEGER DEFAULT NULL, '
            . 'first_event_id BIGINT DEFAULT NULL, '
            . 'last_event_id BIGINT DEFAULT NULL, '
            . 'started_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'written_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (id), '
            . "CONSTRAINT core_npc_diary_source CHECK (source IN ('requested', 'after_wait', 'after_sleep', 'background_life')), "
            // A running row has no text yet; a failed one (automatic only) ended without text; a written one has its text.
            . "CONSTRAINT core_npc_diary_status CHECK ((status = 'running' AND text IS NULL AND written_at IS NULL) "
            . "OR (status = 'failed' AND source IN ('after_wait', 'after_sleep') AND text IS NULL AND written_at IS NOT NULL) "
            . "OR (status = 'written' AND text IS NOT NULL AND LENGTH(text) >= 1 AND written_at IS NOT NULL)), "
            . "CONSTRAINT core_npc_diary_text CHECK (source = 'background_life' OR text IS NULL OR LENGTH(text) <= 4000), "
            . 'CONSTRAINT core_npc_diary_time CHECK (gamets >= 0 AND gametm >= 0), '
            // What each source must, and must not, carry.
            . "CONSTRAINT core_npc_diary_requested CHECK (source <> 'requested' OR (status IN ('running', 'written') "
            . "AND operation_id IS NOT NULL AND source_digest {$hex} AND {$sources} AND first_event_id IS NOT NULL AND last_event_id IS NOT NULL "
            . 'AND wait_id IS NULL AND run_id IS NULL)), '
            . "CONSTRAINT core_npc_diary_automatic CHECK (source NOT IN ('after_wait', 'after_sleep') OR (wait_id IS NOT NULL "
            . "AND wait_event_id IS NOT NULL AND session_id IS NOT NULL AND consent_id IS NOT NULL AND destination_digest {$hex} "
            . "AND source_digest {$hex} AND {$sources} AND last_event_id IS NOT NULL AND operation_id IS NULL AND run_id IS NULL)), "
            . "CONSTRAINT core_npc_diary_background_life CHECK (source <> 'background_life' OR (status = 'written' "
            . 'AND operation_id IS NULL AND wait_id IS NULL AND source_digest IS NULL AND source_event_ids IS NULL)), '
            . 'CONSTRAINT core_npc_diary_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_diary_character_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_diary_connector_fk FOREIGN KEY (connector_id) '
            . 'REFERENCES core_llm_connector (id) ON DELETE SET NULL, '
            // An entry written from lines goes with the newest of them, and an automatic one with its wait, when a load cuts them.
            . 'CONSTRAINT core_npc_diary_last_event_fk FOREIGN KEY (last_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_npc_diary_wait_event_fk FOREIGN KEY (wait_event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_npc_diary_operation_key ON core_npc_diary (operation_id)');
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_npc_diary_requested_key '
            . "ON core_npc_diary (playthrough_id, character_id, source_digest) WHERE source = 'requested'"
        );
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_npc_diary_wait_key '
            . "ON core_npc_diary (playthrough_id, character_id, wait_id) WHERE source IN ('after_wait', 'after_sleep')"
        );
        // One automatic call out per author at a time, whatever the wait.
        $this->addSql(
            'CREATE UNIQUE INDEX IF NOT EXISTS core_npc_diary_wait_running_key '
            . "ON core_npc_diary (playthrough_id, character_id) WHERE status = 'running' AND source IN ('after_wait', 'after_sleep')"
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_npc_diary_read_idx '
            . 'ON core_npc_diary (playthrough_id, character_id, gamets DESC, gametm DESC, id DESC)'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_diary_time_idx ON core_npc_diary (playthrough_id, gamets, id)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_diary_last_event_idx ON core_npc_diary (last_event_id)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_diary_wait_event_idx ON core_npc_diary (wait_event_id)');

        $this->addSql(<<<'SQL'
            DO $do$
            DECLARE
                bgl BOOLEAN := to_regclass(format('%I.core_bgl_diary', current_schema())) IS NOT NULL;
                requested BOOLEAN := to_regclass(format('%I.core_requested_diary', current_schema())) IS NOT NULL;
                waited BOOLEAN := to_regclass(format('%I.core_wait_diary', current_schema())) IS NOT NULL;
            BEGIN
                -- Background Life entries first, with their IDs, so the memories that point at them stay valid.
                IF bgl THEN
                    INSERT INTO core_npc_diary (id, playthrough_id, character_id, source, status, gamets, gametm, text,
                        location_id, run_id, started_at, written_at)
                    SELECT d.id, d.playthrough_id, d.character_id, 'background_life', 'written', GREATEST(d.gamets, 0), 0, d.text,
                        d.location_id, d.run_id, d.created_at, d.created_at
                    FROM core_bgl_diary d
                    WHERE d.text <> ''
                        AND EXISTS (SELECT 1 FROM core_playthrough p WHERE p.playthrough_id = d.playthrough_id)
                        AND EXISTS (SELECT 1 FROM core_npc n WHERE n.character_id = d.character_id)
                    ON CONFLICT (id) DO NOTHING;
                END IF;
                PERFORM setval(pg_get_serial_sequence(format('%I.core_npc_diary', current_schema()), 'id'),
                    GREATEST((SELECT COALESCE(MAX(id), 0) FROM core_npc_diary), 1), (SELECT COUNT(*) > 0 FROM core_npc_diary));
                IF requested THEN
                    INSERT INTO core_npc_diary (playthrough_id, character_id, source, status, gamets, gametm, text, connector_id,
                        operation_id, source_digest, source_event_ids, source_count, first_event_id, last_event_id, started_at, written_at)
                    SELECT playthrough_id, character_id, 'requested', status, gamets, gametm, text, connector_id,
                        operation_id, source_digest, source_event_ids, source_count, first_event_id, last_event_id, started_at, written_at
                    FROM core_requested_diary ORDER BY id
                    ON CONFLICT DO NOTHING;
                END IF;
                IF waited THEN
                    INSERT INTO core_npc_diary (playthrough_id, character_id, source, status, gamets, gametm, text, connector_id,
                        wait_id, wait_event_id, session_id, consent_id, destination_digest, source_digest, source_event_ids,
                        source_count, last_event_id, started_at, written_at)
                    SELECT playthrough_id, character_id, provenance, status, gamets, gametm, text, connector_id,
                        wait_id, wait_event_id, session_id, consent_id, destination_digest, source_digest, source_event_ids,
                        source_count, last_event_id, started_at, finished_at
                    FROM core_wait_diary ORDER BY id
                    ON CONFLICT DO NOTHING;
                END IF;
                -- Every NPC diary entry can now become a memory; the Background Life ones already did, under bgl_diary.
                IF to_regclass(format('%I.core_memory', current_schema())) IS NOT NULL THEN
                    UPDATE core_memory SET source_type = 'npc_diary' WHERE source_type = 'bgl_diary';
                END IF;
                DROP TABLE IF EXISTS core_bgl_diary;
                DROP TABLE IF EXISTS core_requested_diary;
                DROP TABLE IF EXISTS core_wait_diary;
                -- The timeline archive keeps rows a large rollback removes, as it did for the three old tables.
                IF to_regprocedure(format('%I.core_timeline_archive_row()', current_schema())) IS NOT NULL
                    AND NOT EXISTS (SELECT 1 FROM pg_trigger t JOIN pg_class c ON c.oid = t.tgrelid
                        WHERE t.tgname = 'core_timeline_archive' AND c.relname = 'core_npc_diary'
                        AND c.relnamespace = current_schema()::regnamespace) THEN
                    EXECUTE format(
                        'CREATE TRIGGER core_timeline_archive AFTER DELETE ON %I.core_npc_diary REFERENCING OLD TABLE AS archived_rows '
                        || 'FOR EACH STATEMENT EXECUTE FUNCTION %I.core_timeline_archive_row()',
                        current_schema(), current_schema()
                    );
                END IF;
            END
            $do$
            SQL);
    }

    /**
     * The three old tables are gone with their separate rules; splitting the entries back is not supported.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('NPC diary entries were merged into core_npc_diary; restore a backup to go back.');
    }
}

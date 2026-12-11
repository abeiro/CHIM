<?php

/**
 * Drops schema nothing reads or writes any more.
 *
 * - core_global_settings_preset: its route and page were removed, so no code can reach it.
 * - The retired reply-timing columns of core_dialogue_request and core_message_queue, and the
 *   core_dialogue_request_traced_idx index over finished_ms.
 * - core_bgl_history.llm_request_id: never written.
 *
 * Every drop uses IF EXISTS, so a fresh install and a second run change nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261209233000 extends AbstractMigration
{
    // The dropped columns of each table, with the SQL type down() adds back.
    private const COLUMNS = [
        'core_dialogue_request' => [
            'prompt_built_ms' => 'INTEGER',
            'first_token_ms' => 'INTEGER',
            'first_line_ms' => 'INTEGER',
            'finished_ms' => 'INTEGER',
        ],
        'core_message_queue' => [
            'tts_first_byte_ms' => 'INTEGER',
            'tts_ms' => 'INTEGER',
            'tts_from_cache' => 'BOOLEAN',
            'fetch_ms' => 'INTEGER',
            'download_ms' => 'INTEGER',
            'queue_wait_ms' => 'INTEGER',
            'audio_ms' => 'INTEGER',
        ],
        'core_bgl_history' => [
            'llm_request_id' => 'BIGINT',
        ],
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Drop core_global_settings_preset, the retired reply-timing columns and index, and core_bgl_history.llm_request_id';
    }

    /**
     * Drops the index before its column, then the columns and the table.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS public.core_dialogue_request_traced_idx');
        foreach (self::COLUMNS as $table => $columns) {
            foreach (array_keys($columns) as $column) {
                $this->addSql("ALTER TABLE public.{$table} DROP COLUMN IF EXISTS {$column}");
            }
        }
        $this->addSql('DROP TABLE IF EXISTS public.core_global_settings_preset');
    }

    /**
     * Adds the columns, index and table back empty. Their values were never read, so nothing is lost.
     */
    public function down(Schema $schema): void
    {
        foreach (self::COLUMNS as $table => $columns) {
            foreach ($columns as $column => $type) {
                $this->addSql("ALTER TABLE public.{$table} ADD COLUMN IF NOT EXISTS {$column} {$type} DEFAULT NULL");
            }
        }
        $this->addSql('CREATE INDEX IF NOT EXISTS core_dialogue_request_traced_idx'
            . ' ON public.core_dialogue_request (id) WHERE finished_ms IS NOT NULL');
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_global_settings_preset ('
            . 'id SERIAL PRIMARY KEY, name VARCHAR(60) NOT NULL, name_key VARCHAR(180) NOT NULL, '
            . 'revision INT NOT NULL, snapshot JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . "CONSTRAINT core_global_settings_preset_name CHECK (btrim(name) <> ''), "
            . 'CONSTRAINT core_global_settings_preset_revision CHECK (revision > 0), '
            . "CONSTRAINT core_global_settings_preset_snapshot CHECK (jsonb_typeof(snapshot) = 'object'), "
            . 'CONSTRAINT core_global_settings_preset_name_key UNIQUE (name_key))');
    }
}

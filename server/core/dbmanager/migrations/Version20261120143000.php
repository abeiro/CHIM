<?php

/**
 * Adds the reply timing columns to the dialogue request, message queue and LLM request log tables.
 *
 * Every column is a nullable whole number of milliseconds (or a nullable flag), so rows written
 * before this migration, and replies whose timing is not recorded, simply keep NULL. A partial index
 * on the traced requests keeps the latency page's read of the newest traced replies short.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261120143000 extends AbstractMigration
{
    // The new columns of each table, with their SQL type.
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
        'core_llm_request_log' => [
            'first_token_ms' => 'INTEGER',
        ],
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add reply timing columns to core_dialogue_request, core_message_queue and core_llm_request_log, and an index of traced requests';
    }

    // Lets the latency page read the newest traced replies without walking every older untraced request.
    private const TRACED_INDEX = 'CREATE INDEX IF NOT EXISTS core_dialogue_request_traced_idx'
        . ' ON public.core_dialogue_request (id) WHERE finished_ms IS NOT NULL';

    /**
     * Adds each column and the traced-replies index unless they are already there, so running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        foreach (self::COLUMNS as $table => $columns) {
            foreach ($columns as $column => $type) {
                $this->addSql("ALTER TABLE public.{$table} ADD COLUMN IF NOT EXISTS {$column} {$type} DEFAULT NULL");
            }
        }
        $this->addSql(self::TRACED_INDEX);
    }

    /**
     * Drops the index and the timing columns; no other data is touched.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS public.core_dialogue_request_traced_idx');
        foreach (self::COLUMNS as $table => $columns) {
            foreach (array_keys($columns) as $column) {
                $this->addSql("ALTER TABLE public.{$table} DROP COLUMN IF EXISTS {$column}");
            }
        }
    }
}

<?php

/**
 * Renames the settings to dotted keys and moves the per-profile and per-NPC overrides into metadata.settings.
 *
 * Global values in core_config_setting take their new key, such as
 * CONTEXT_MAX_EVENTS -> context.max_events. The middle-term switch, until now
 * MIDDLE_TERM_MEMORY_ENABLED at the top of a profile's metadata and
 * middle_term_enabled at the top of an NPC's, becomes
 * settings."memory.middle_term.enabled" in both. A profile's
 * CONTEXT_INCLUDE_BOOK_READS becomes settings."context.include.book_read".
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105130000 extends AbstractMigration
{
    // Old global key => new key.
    private const RENAMED_KEYS = [
        'PLAYER_TTS' => 'player.tts',
        'PLAYER_VOICE_ID' => 'player.voice_id',
        'CONTEXT_MAX_EVENTS' => 'context.max_events',
        'CONTEXT_MAX_TOKENS' => 'context.max_tokens',
        'CONTEXT_INCLUDE_BOOK_READS' => 'context.include.book_read',
        'MEMORY_SUMMARY_LLM_CONNECTOR_ID' => 'memory.summary.llm_connector_id',
        'MIDDLE_TERM_LLM_CONNECTOR_ID' => 'memory.middle_term.llm_connector_id',
        'MEMORY_WINDOW_GAMETS' => 'memory.window.gamets',
        'MEMORY_WINDOW_MIN_EVENTS' => 'memory.window.min_events',
        'MEMORY_WINDOW_SETTLE_GAMETS' => 'memory.window.settle_gamets',
        'MIDDLE_TERM_MIN_MEMORIES' => 'memory.middle_term.min_memories',
        'MIDDLE_TERM_KEEP' => 'memory.middle_term.keep',
        'MINIME_ENABLED' => 'minime.enabled',
        'MINIME_URL' => 'minime.url',
        'MINIME_TIMEOUT_MS' => 'minime.timeout_ms',
        'MEMORY_RECALL_LIMIT' => 'memory.recall.limit',
        'MEMORY_RECALL_THRESHOLD' => 'memory.recall.threshold',
        'MEMORY_POST_RECALL_THRESHOLD' => 'memory.recall.post_threshold',
        'MEMORY_FTS_THRESHOLD' => 'memory.fts.threshold',
        'MEMORY_EMBEDDING_DIMENSIONS' => 'memory.embedding.dimensions',
    ];

    // Metadata key at the top level => override key inside metadata.settings, per table.
    private const MOVED_OVERRIDES = [
        'core_profiles' => [
            'MIDDLE_TERM_MEMORY_ENABLED' => 'memory.middle_term.enabled',
            'CONTEXT_INCLUDE_BOOK_READS' => 'context.include.book_read',
        ],
        'core_npc' => [
            'middle_term_enabled' => 'memory.middle_term.enabled',
        ],
    ];

    /**
     * Renames the global keys and moves the overrides into metadata.settings.
     */
    public function up(Schema $schema): void
    {
        foreach (self::RENAMED_KEYS as $old => $new) {
            $this->renameKey($old, $new);
        }
        foreach (self::MOVED_OVERRIDES as $table => $keys) {
            foreach ($keys as $old => $new) {
                // An override already in settings wins over the old top-level one.
                $this->addSql(
                    "UPDATE public.{$table} SET metadata = (metadata - '{$old}') || jsonb_build_object('settings', "
                    . "jsonb_build_object('{$new}', metadata->'{$old}') || COALESCE(metadata->'settings', '{}'::jsonb)) "
                    . "WHERE metadata->'{$old}' IS NOT NULL"
                );
            }
        }
    }

    /**
     * Puts the old keys back, and the moved overrides back at the top of the metadata.
     */
    public function down(Schema $schema): void
    {
        foreach (self::RENAMED_KEYS as $old => $new) {
            $this->renameKey($new, $old);
        }
        foreach (self::MOVED_OVERRIDES as $table => $keys) {
            foreach ($keys as $old => $new) {
                $this->addSql(
                    "UPDATE public.{$table} SET metadata = jsonb_set(metadata, '{settings}', (metadata->'settings') - '{$new}') "
                    . "|| jsonb_build_object('{$old}', metadata->'settings'->'{$new}') "
                    . "WHERE metadata->'settings'->'{$new}' IS NOT NULL"
                );
            }
            // Leaves no empty settings object behind.
            $this->addSql("UPDATE public.{$table} SET metadata = metadata - 'settings' WHERE metadata->'settings' = '{}'::jsonb");
        }
    }

    /**
     * Gives a stored global setting a new key, unless a value is already stored under the new one.
     */
    private function renameKey(string $from, string $to): void
    {
        $this->addSql(
            "UPDATE public.core_config_setting SET config_key = '{$to}' WHERE config_key = '{$from}' "
            . "AND NOT EXISTS (SELECT 1 FROM public.core_config_setting WHERE config_key = '{$to}')"
        );
        $this->addSql("DELETE FROM public.core_config_setting WHERE config_key = '{$from}'");
    }
}

<?php

/**
 * Renames the stored decision-model values to "decision".
 *
 * conversations.next_speaker takes "decision" for the old decision value, globally and in any Profile or NPC
 * override. An LLM connector whose driver holds an old decision driver name takes "decision" or
 * "decision_openrouter". The two retired Rechat decision settings are removed from core_config_setting and from
 * Profile and NPC overrides; older exports and presets that still carry them are skipped on import. A fresh install
 * has none of these values, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270219090000 extends AbstractMigration
{
    // Old stored value => new stored value. These old values exist only in data written before this migration.
    private const NEXT_SPEAKER = ['jev' => 'decision'];
    private const CONNECTOR_DRIVERS = ['jev' => 'decision', 'jev_openrouter' => 'decision_openrouter'];
    private const RETIRED_KEYS = ['dialogue.rechat.jev_decision', 'dialogue.rechat.jev_connector_id'];
    private const OVERRIDE_TABLES = ['core_profiles', 'core_npc'];

    /** Names the change in server status. */
    public function getDescription(): string
    {
        return 'Store the decision model values under decision names and remove the retired Rechat decision settings';
    }

    /** Rewrites the old decision values and removes the retired settings. */
    public function up(Schema $schema): void
    {
        foreach (self::NEXT_SPEAKER as $old => $new) {
            $this->renameNextSpeaker($old, $new);
        }
        foreach (self::CONNECTOR_DRIVERS as $old => $new) {
            $this->addSql('UPDATE core_llm_connector SET driver = :new WHERE driver = :old', ['old' => $old, 'new' => $new]);
        }
        foreach (self::RETIRED_KEYS as $key) {
            $this->addSql('DELETE FROM core_config_setting WHERE config_key = :key', ['key' => $key]);
            foreach (self::OVERRIDE_TABLES as $table) {
                $this->addSql(
                    "UPDATE {$table} SET metadata = jsonb_set(metadata, ARRAY['settings'], (metadata -> 'settings') - CAST(:key AS text)) "
                    . "WHERE jsonb_typeof(metadata -> 'settings') = 'object' AND jsonb_exists(metadata -> 'settings', :key)",
                    ['key' => $key]
                );
            }
        }
    }

    /** Puts the old decision values back; the removed retired settings cannot be reconstructed. */
    public function down(Schema $schema): void
    {
        foreach (self::NEXT_SPEAKER as $old => $new) {
            $this->renameNextSpeaker($new, $old);
        }
        foreach (self::CONNECTOR_DRIVERS as $old => $new) {
            $this->addSql('UPDATE core_llm_connector SET driver = :old WHERE driver = :new', ['old' => $old, 'new' => $new]);
        }
    }

    /** Replaces one conversations.next_speaker value in the global row and in every Profile and NPC override. */
    private function renameNextSpeaker(string $from, string $to): void
    {
        $params = ['key' => 'conversations.next_speaker', 'from' => json_encode($from), 'to' => json_encode($to)];
        $this->addSql(
            'UPDATE core_config_setting SET config_value = CAST(:to AS jsonb), updated_at = CURRENT_TIMESTAMP '
            . 'WHERE config_key = :key AND config_value = CAST(:from AS jsonb)',
            $params
        );
        foreach (self::OVERRIDE_TABLES as $table) {
            $this->addSql(
                "UPDATE {$table} SET metadata = jsonb_set(metadata, ARRAY['settings', CAST(:key AS text)], CAST(:to AS jsonb)) "
                . "WHERE jsonb_typeof(metadata -> 'settings') = 'object' AND metadata -> 'settings' -> CAST(:key AS text) = CAST(:from AS jsonb)",
                $params
            );
        }
    }
}

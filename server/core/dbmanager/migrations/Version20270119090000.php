<?php

/**
 * Removes the retired Active quests part now that the Quest journal section carries the whole journal.
 *
 * The follower's automatic journal objectives had a switch (context.include.active_quests) and a Prompt sections
 * entry (active_quests). Both are gone: the quest_journal section now lists every journal quest, tracked ones first.
 * Saved values of the switch are deleted (Global, profiles and NPCs), and active_quests is taken out of every saved
 * Prompt sections list, so no stored list names a section that no longer exists. Saved presets are left as they are:
 * reading one drops the retired key and the retired list entry. Fresh installs have nothing to change, and running it
 * again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270119090000 extends AbstractMigration
{
    private const SWITCH_KEY = 'context.include.active_quests';
    private const LIST_KEY = 'context.prompt_excluded_sections';
    private const SECTION = 'active_quests';

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Remove the retired Active quests switch and Prompt sections entry, merged into Quest journal';
    }

    /**
     * Deletes the saved switch values and strips the retired entry from every saved Prompt sections list.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('DELETE FROM core_config_setting WHERE config_key = :switch', ['switch' => self::SWITCH_KEY]);
        $this->addSql(
            'UPDATE core_config_setting SET config_value = config_value - CAST(:section AS text) '
            . "WHERE config_key = :list AND jsonb_typeof(config_value) = 'array' AND jsonb_exists(config_value, :section)",
            ['section' => self::SECTION, 'list' => self::LIST_KEY]
        );
        foreach (['core_profiles', 'core_npc'] as $table) {
            $this->addSql(
                "UPDATE {$table} SET metadata = jsonb_set(metadata, ARRAY['settings'], (metadata -> 'settings') - CAST(:switch AS text)) "
                . "WHERE jsonb_typeof(metadata -> 'settings') = 'object' AND jsonb_exists(metadata -> 'settings', :switch)",
                ['switch' => self::SWITCH_KEY]
            );
            $this->addSql(
                "UPDATE {$table} SET metadata = jsonb_set(metadata, ARRAY['settings', CAST(:list AS text)], "
                . "(metadata -> 'settings' -> :list) - CAST(:section AS text)) "
                . "WHERE jsonb_typeof(metadata -> 'settings' -> :list) = 'array' AND jsonb_exists(metadata -> 'settings' -> :list, :section)",
                ['section' => self::SECTION, 'list' => self::LIST_KEY]
            );
        }
    }

    /**
     * Leaves the data as it is: the switch and the section no longer exist to restore.
     */
    public function down(Schema $schema): void
    {
    }
}

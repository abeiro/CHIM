<?php

/**
 * Keeps saved Prompt sections lists meaning what they meant when the list became the one control for three parts.
 *
 * How strong nearby actors look, nearby people's groups and a follower's view of your journal each had an off-by-default
 * switch (context.include.power_awareness, context.include.nearby_actor_factions, context.include.active_quests). The
 * switches now default to on and the Prompt sections list leaves those parts out by default instead. A list saved
 * earlier (Global, a profile or an NPC) did not name them, so each such list gets the part added, which keeps it out
 * as before. A part whose switch was ever saved as on, anywhere, is left alone, since someone chose to show it.
 * Fresh installs have no saved lists. Running it again adds nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270118090000 extends AbstractMigration
{
    private const LIST_KEY = 'context.prompt_excluded_sections';

    // The old switch of each part, and the Prompt sections row that now controls it.
    private const PARTS = [
        'context.include.power_awareness' => 'nearby_actors.power_awareness',
        'context.include.nearby_actor_factions' => 'nearby_actors.factions',
        'context.include.active_quests' => 'active_quests',
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add three parts to saved Prompt sections lists so they stay left out after the list became their one control';
    }

    /**
     * Adds each part to every saved list that does not name it, unless its old switch was saved as on somewhere.
     */
    public function up(Schema $schema): void
    {
        foreach (self::PARTS as $switch => $section) {
            // A switch saved as on, at any level, means someone showed the part; their lists stay as they are.
            $shown = (bool) $this->connection->fetchOne(
                "SELECT EXISTS (SELECT 1 FROM core_config_setting WHERE config_key = :switch AND config_value = 'true'::jsonb)"
                . " OR EXISTS (SELECT 1 FROM core_profiles WHERE metadata -> 'settings' -> :switch = 'true'::jsonb)"
                . " OR EXISTS (SELECT 1 FROM core_npc WHERE metadata -> 'settings' -> :switch = 'true'::jsonb)",
                ['switch' => $switch]
            );
            if ($shown) {
                continue;
            }
            $this->addSql(
                'UPDATE core_config_setting SET config_value = config_value || to_jsonb(CAST(:section AS text)) '
                . "WHERE config_key = :list AND jsonb_typeof(config_value) = 'array' AND NOT jsonb_exists(config_value, :section)",
                ['section' => $section, 'list' => self::LIST_KEY]
            );
            foreach (['core_profiles', 'core_npc'] as $table) {
                $this->addSql(
                    "UPDATE {$table} SET metadata = jsonb_set(metadata, ARRAY['settings', CAST(:list AS text)], "
                    . "(metadata -> 'settings' -> :list) || to_jsonb(CAST(:section AS text))) "
                    . "WHERE jsonb_typeof(metadata -> 'settings' -> :list) = 'array' AND NOT jsonb_exists(metadata -> 'settings' -> :list, :section)",
                    ['section' => $section, 'list' => self::LIST_KEY]
                );
            }
        }
    }

    /**
     * Leaves the lists as they are: the added parts are ordinary list entries a user can tick again.
     */
    public function down(Schema $schema): void
    {
    }
}

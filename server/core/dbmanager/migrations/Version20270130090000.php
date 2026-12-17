<?php

declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270130090000 extends AbstractMigration
{
    public function getDescription(): string
    {
        return 'Remove Profile and NPC overrides for the Global Clean up NPC emotes setting';
    }

    public function up(Schema $schema): void
    {
        foreach (['core_profiles', 'core_npc'] as $table) {
            $this->addSql(
                "UPDATE {$table} SET metadata = jsonb_set(metadata, ARRAY['settings'], (metadata -> 'settings') - CAST(:switch AS text)) "
                . "WHERE jsonb_typeof(metadata -> 'settings') = 'object' AND jsonb_exists(metadata -> 'settings', :switch)",
                ['switch' => 'dialogue.inline_narration.strip_npc_marks']
            );
        }
    }

    public function down(Schema $schema): void
    {
        // The former overrides cannot be reconstructed.
    }
}

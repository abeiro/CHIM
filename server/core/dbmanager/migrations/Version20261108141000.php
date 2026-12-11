<?php

/** Adds new-NPC profile rules without updating any existing NPC. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261108141000 extends AbstractMigration
{
    /** Stores exact matchers and clears a rule's target when the profile is deleted. */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_npc_profile_rule (
                id SERIAL PRIMARY KEY,
                label VARCHAR(100) NOT NULL CHECK (btrim(label) <> ''),
                enabled BOOLEAN NOT NULL DEFAULT TRUE,
                priority INTEGER NOT NULL DEFAULT 0,
                profile_id INTEGER REFERENCES core_profiles (id) ON DELETE SET NULL,
                race VARCHAR(128) CHECK (btrim(race) <> ''),
                gender VARCHAR(6) CHECK (gender IN ('female', 'male')),
                actor_class VARCHAR(128) CHECK (btrim(actor_class) <> ''),
                plugin VARCHAR(255) CHECK (plugin ~ '^[^/]+\.(esm|esp|esl)$'),
                local_formid VARCHAR(8) CHECK (local_formid IS NULL OR (plugin IS NOT NULL AND local_formid ~ '^[0-9A-F]{8}$')),
                CONSTRAINT core_npc_profile_rule_has_matcher CHECK (
                    COALESCE(race, gender, actor_class, plugin) IS NOT NULL
                )
            )
            SQL);
    }

    /** Removes the rules. Assigned NPC profiles remain stored on the NPCs. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_npc_profile_rule');
    }
}

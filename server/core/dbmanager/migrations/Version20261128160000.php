<?php

/**
 * Makes core_npc.dynamic_profile a three-state choice: NULL inherits biography.dynamic.npc_default, 1 is on, 0 is off.
 *
 * Valid stored values are kept: the NPC editor already saves
 * an explicit Off as 0, so a 0 is a choice and stays No, while NULL, which
 * NPCs got when nothing was chosen, now means Inherit. Only a check is
 * added, which keeps the column to NULL, 0 or 1. New NPCs keep the column
 * default NULL. Legacy integers outside 0 and 1 keep their previous effective Off.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128160000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Let NPCs inherit their Dynamic profile from biography.dynamic.npc_default';
    }

    /**
     * Keeps 0, 1 and NULL, normalizes unsupported values, and adds the three-value check.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc ALTER COLUMN dynamic_profile SET DEFAULT NULL');
        $this->addSql('UPDATE core_npc SET dynamic_profile = 0 WHERE dynamic_profile NOT IN (0, 1)');
        $this->addSql('ALTER TABLE core_npc DROP CONSTRAINT IF EXISTS core_npc_dynamic_profile_check');
        $this->addSql('ALTER TABLE core_npc ADD CONSTRAINT core_npc_dynamic_profile_check CHECK (dynamic_profile IS NULL OR dynamic_profile IN (0, 1))');
    }

    /**
     * Drops the check; stored values, NULL included, stay as they are.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc DROP CONSTRAINT IF EXISTS core_npc_dynamic_profile_check');
    }
}

<?php

/**
 * Stores whether the game marks an actor essential (extension API 1.15): core_npc_actor.is_essential, null until the
 * game sends it in npc.add.
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261218090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_npc_actor.is_essential';
    }

    /**
     * Adds the nullable flag; existing actors stay unknown until their next registration.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_actor ADD COLUMN IF NOT EXISTS is_essential BOOLEAN DEFAULT NULL');
    }

    /**
     * Removes the flag.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_actor DROP COLUMN IF EXISTS is_essential');
    }
}

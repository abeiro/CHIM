<?php

/**
 * Stores whether the game says an NPC is a vampire, so the server decides whether vampire feed is offered.
 *
 * core_npc_actor gets is_vampire, NULL until a registration says so. npc.add replaces it on each registration
 * (a vampire can be cured). Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version00000000000005 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Store whether the game reports an NPC as a vampire (core_npc_actor.is_vampire)';
    }

    /**
     * Adds the nullable flag; existing rows stay NULL until their next registration.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_actor ADD COLUMN IF NOT EXISTS is_vampire BOOLEAN DEFAULT NULL');
    }

    /**
     * Removes the flag again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_actor DROP COLUMN IF EXISTS is_vampire');
    }
}

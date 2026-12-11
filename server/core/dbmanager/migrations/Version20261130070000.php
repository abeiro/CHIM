<?php

/**
 * Lower-cases the plugin names of the Background Life merchant catalog, as core_npc_actor keeps them.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261130070000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Lower-case core_bgl_merchant plugin names so catalog merchants match their registered NPCs';
    }

    /**
     * Drops a row whose lower-cased twin already exists, then lower-cases the rest; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('DELETE FROM core_bgl_merchant m USING core_bgl_merchant k WHERE m.plugin <> LOWER(m.plugin) '
            . 'AND k.playthrough_id = m.playthrough_id AND k.plugin = LOWER(m.plugin) AND k.refid = m.refid');
        $this->addSql('UPDATE core_bgl_merchant SET plugin = LOWER(plugin) WHERE plugin <> LOWER(plugin)');
    }

    /**
     * Nothing to undo: the game's spelling of a plugin name is not kept.
     */
    public function down(Schema $schema): void
    {
    }
}

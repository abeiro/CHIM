<?php

/**
 * Lets Rotate follow the chat modes ticked In rotation for every NPC that has not opted out.
 *
 * dialogue.connector.rotate now defaults to on and has no Global row in Settings: the ticks on the chat modes decide
 * what Rotate picks. A Global value saved earlier (off by default before) would leave Rotate doing nothing with no way
 * to change it, so the Global row is removed and the default applies. Profile and NPC values stay: they are the
 * in-game Random LLM opt-outs. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270202090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Remove the Global Include in rotation value so Rotate follows the chat modes ticked In rotation';
    }

    /**
     * Removes the stored Global value of dialogue.connector.rotate.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_config_setting WHERE config_key = 'dialogue.connector.rotate'");
    }

    /**
     * Leaves the setting at its default: the removed value cannot be told apart from one never saved.
     */
    public function down(Schema $schema): void
    {
    }
}

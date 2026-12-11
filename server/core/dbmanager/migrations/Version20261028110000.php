<?php

/**
 * Supports runtime reference resolution: stores resolved character IDs on dialogue
 * requests and indexes the plugin prefix and actor plugin/baseid lookups.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261028110000 extends AbstractMigration
{
    /**
     * Adds the character ID columns and the lookup indexes.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_dialogue_request '
            . 'ADD COLUMN speaker_character_id INTEGER DEFAULT NULL, '
            . 'ADD COLUMN listener_character_id INTEGER DEFAULT NULL'
        );
        $this->addSql('CREATE INDEX core_plugins_formid_prefix_idx ON public.core_plugins (formid_prefix)');
        $this->addSql('CREATE INDEX core_npc_actor_plugin_baseid_idx ON public.core_npc_actor (plugin, baseid)');
    }

    /**
     * Removes the indexes and the character ID columns.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX public.core_npc_actor_plugin_baseid_idx');
        $this->addSql('DROP INDEX public.core_plugins_formid_prefix_idx');
        $this->addSql(
            'ALTER TABLE public.core_dialogue_request '
            . 'DROP COLUMN speaker_character_id, DROP COLUMN listener_character_id'
        );
    }
}

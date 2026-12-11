<?php

/**
 * Lets core_npc_actor hold actors created while the game runs (FF FormID).
 *
 * Such actors have no plugin: they are stored with plugin '' and the full rid
 * as refid, so the foreign key from plugin to core_plugins is dropped. The
 * nearest plugin base record of a spawned actor goes to template_plugin and
 * template_formid. When the game reuses an FF FormID for another actor, the
 * link moves to the new NPC and keeps the previous one in
 * replaced_character_id and replaced_name, so a load from before the reuse
 * can give it back.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105150000 extends AbstractMigration
{
    /**
     * Drops the plugin foreign key and adds the template and replaced-owner columns.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_npc_actor '
            . 'DROP CONSTRAINT IF EXISTS core_npc_actor_plugin_fk, '
            . 'ADD COLUMN template_plugin TEXT DEFAULT NULL, '
            . 'ADD COLUMN template_formid VARCHAR(16) DEFAULT NULL, '
            . 'ADD COLUMN replaced_character_id INTEGER DEFAULT NULL, '
            . 'ADD COLUMN replaced_name TEXT DEFAULT NULL'
        );
    }

    /**
     * Removes runtime actors, drops the new columns, and restores the plugin foreign key.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM public.core_npc_actor WHERE plugin = ''");
        $this->addSql(
            'ALTER TABLE public.core_npc_actor '
            . 'DROP COLUMN replaced_name, '
            . 'DROP COLUMN replaced_character_id, '
            . 'DROP COLUMN template_formid, '
            . 'DROP COLUMN template_plugin, '
            . 'ADD CONSTRAINT core_npc_actor_plugin_fk FOREIGN KEY (plugin) '
            . 'REFERENCES public.core_plugins (canonical_name) ON DELETE CASCADE'
        );
    }
}

<?php

/**
 * Adds the table of installed extensions and renames the NPC column that holds extension data.
 *
 * core_extensions has one row per extension folder found: its version, its
 * state (enabled, disabled, invalid...), its saved settings and its recent
 * failures. core_npc.plugin_extended_data, unused so far, becomes
 * extensions_data, the only NPC column extensions write; the NPC states
 * kept for save points are renamed too, so loading an older save keeps them.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261103120000 extends AbstractMigration
{
    /**
     * Creates core_extensions and renames plugin_extended_data to extensions_data.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_extensions ('
            . 'id TEXT NOT NULL, name TEXT NOT NULL, version TEXT NOT NULL, state TEXT NOT NULL, '
            . "settings JSONB NOT NULL DEFAULT '{}', "
            . 'failure_count INTEGER NOT NULL DEFAULT 0, '
            . 'failures_since TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'last_error TEXT DEFAULT NULL, last_error_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'installed_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (id)'
            . ')'
        );

        $this->addSql('ALTER TABLE public.core_npc RENAME COLUMN plugin_extended_data TO extensions_data');
        // The stored hash is md5 of the row as JSON, so it is recomputed with the new key name.
        $this->addSql(
            "UPDATE public.core_npc_history SET state = (state - 'plugin_extended_data') "
            . "|| jsonb_build_object('extensions_data', state -> 'plugin_extended_data') "
            . "WHERE jsonb_exists(state, 'plugin_extended_data')"
        );
        $this->addSql('UPDATE public.core_npc_history SET state_hash = md5(state::text)');
    }

    /**
     * Restores the old column name and drops core_extensions.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "UPDATE public.core_npc_history SET state = (state - 'extensions_data') "
            . "|| jsonb_build_object('plugin_extended_data', state -> 'extensions_data') "
            . "WHERE jsonb_exists(state, 'extensions_data')"
        );
        $this->addSql('UPDATE public.core_npc_history SET state_hash = md5(state::text)');
        $this->addSql('ALTER TABLE public.core_npc RENAME COLUMN extensions_data TO plugin_extended_data');
        $this->addSql('DROP TABLE public.core_extensions');
    }
}

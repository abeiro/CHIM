<?php

/**
 * Creates core_bgl_conversation: conversations Background Life simulated between an NPC and someone near it.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_bgl_conversation for conversations between Background Life NPCs and people near them';
    }

    /**
     * Creates the table and its two lookups: by the roster NPC and by its partner.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_bgl_conversation ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, gamets BIGINT NOT NULL, character_id INT NOT NULL, '
            . 'partner_character_id INT NULL, partner_name TEXT NOT NULL, partner_plugin TEXT NULL, partner_refid TEXT NULL, '
            . "location_id BIGINT NULL, kind TEXT NOT NULL CHECK (kind IN ('stay', 'trade')), ledger_id BIGINT NULL, "
            . 'lines JSONB NOT NULL, summary TEXT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_bgl_conversation_npc_idx ON public.core_bgl_conversation (playthrough_id, character_id, gamets)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_bgl_conversation_partner_idx '
            . 'ON public.core_bgl_conversation (playthrough_id, partner_character_id, gamets)');
    }

    /**
     * Drops the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_bgl_conversation');
    }
}

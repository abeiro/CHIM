<?php

/**
 * Creates core_bgl_ledger: every item or gold movement a Background Life NPC proposed, and what the server decided.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261119200000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_bgl_ledger for the Background Life economy';
    }

    /**
     * Creates the ledger and its index by NPC and game time.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE public.core_bgl_ledger ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, character_id INT NOT NULL, gamets BIGINT NOT NULL, '
            . 'run_id BIGINT NULL, '
            . "action TEXT NOT NULL CHECK (action IN ('work', 'sell', 'unknown')), "
            . "status TEXT NOT NULL CHECK (status IN ('simulated', 'refused')), "
            . "counterpart TEXT NOT NULL DEFAULT 'market', "
            . 'item_name TEXT NULL, item_rid TEXT NULL, count INT NULL, unit_price INT NULL, '
            . 'gold_delta INT NOT NULL DEFAULT 0, gold_before INT NULL, item_count_before INT NULL, '
            . 'reason TEXT NULL, refusal TEXT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
        $this->addSql('CREATE INDEX core_bgl_ledger_npc_idx ON public.core_bgl_ledger (playthrough_id, character_id, gamets)');
    }

    /**
     * Drops the ledger.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_bgl_ledger');
    }
}

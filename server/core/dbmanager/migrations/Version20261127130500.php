<?php

/**
 * Lets the Background Life ledger hold real deals: purchases from merchants, and the game's outcome of each transfer.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127130500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add buy, real deal statuses, the merchant and the game transfer to core_bgl_ledger';
    }

    /**
     * Widens the action and status checks and adds the merchant and transfer columns.
     *
     * Every statement may run again: a database that ran this change before under the version 20261127120000, which
     * unstable gave to another migration, already has the columns and checks.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_bgl_ledger ADD COLUMN IF NOT EXISTS merchant_character_id INT DEFAULT NULL');
        $this->addSql('ALTER TABLE public.core_bgl_ledger ADD COLUMN IF NOT EXISTS transfer JSONB DEFAULT NULL');
        $this->addSql('ALTER TABLE public.core_bgl_ledger DROP CONSTRAINT IF EXISTS core_bgl_ledger_action_check');
        $this->addSql("ALTER TABLE public.core_bgl_ledger ADD CONSTRAINT core_bgl_ledger_action_check CHECK (action IN ('work', 'sell', 'buy', 'unknown'))");
        $this->addSql('ALTER TABLE public.core_bgl_ledger DROP CONSTRAINT IF EXISTS core_bgl_ledger_status_check');
        $this->addSql('ALTER TABLE public.core_bgl_ledger ADD CONSTRAINT core_bgl_ledger_status_check '
            . "CHECK (status IN ('simulated', 'refused', 'proposed', 'executed', 'failed', 'uncertain'))");
    }

    /**
     * Removes real deals and purchases, then restores the simulated-only checks and drops the new columns.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM public.core_bgl_ledger WHERE action = 'buy' OR status NOT IN ('simulated', 'refused')");
        $this->addSql('ALTER TABLE public.core_bgl_ledger DROP CONSTRAINT IF EXISTS core_bgl_ledger_action_check');
        $this->addSql("ALTER TABLE public.core_bgl_ledger ADD CONSTRAINT core_bgl_ledger_action_check CHECK (action IN ('work', 'sell', 'unknown'))");
        $this->addSql('ALTER TABLE public.core_bgl_ledger DROP CONSTRAINT IF EXISTS core_bgl_ledger_status_check');
        $this->addSql("ALTER TABLE public.core_bgl_ledger ADD CONSTRAINT core_bgl_ledger_status_check CHECK (status IN ('simulated', 'refused'))");
        $this->addSql('ALTER TABLE public.core_bgl_ledger DROP COLUMN transfer');
        $this->addSql('ALTER TABLE public.core_bgl_ledger DROP COLUMN merchant_character_id');
    }
}

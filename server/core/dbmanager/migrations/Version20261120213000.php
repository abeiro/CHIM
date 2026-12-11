<?php

/**
 * Adds core_context_event.expires_gamets: the game time from which a short-lived event is no longer offered to prompts.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261120213000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the expiry game time of short-lived context events';
    }

    /**
     * Adds the nullable column and an index over the rows that have an expiry; existing events get none.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_context_event ADD COLUMN IF NOT EXISTS expires_gamets BIGINT NULL');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_context_event_expiry_idx '
            . 'ON public.core_context_event (playthrough_id, expires_gamets) WHERE expires_gamets IS NOT NULL');
    }

    /**
     * Drops the index and the column; events that had expired are offered to prompts again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS public.core_context_event_expiry_idx');
        $this->addSql('ALTER TABLE public.core_context_event DROP COLUMN IF EXISTS expires_gamets');
    }
}

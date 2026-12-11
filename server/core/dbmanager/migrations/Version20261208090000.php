<?php

/**
 * Adds the partial index the reanimated-state read uses.
 *
 * Every dialogue prompt asks for the playthrough's reanimation events; the
 * index holds only those, so a long history costs nothing. Running this again
 * changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261208090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Index reanimation events';
    }

    /**
     * Creates the index unless it exists.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_context_event_reanimation_idx ON public.core_context_event (playthrough_id, gamets) '
            . "WHERE (payload->>'action') IN ('reanimate', 'reanimated', 'reanimation_end')"
        );
    }

    /**
     * Drops the index.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS public.core_context_event_reanimation_idx');
    }
}

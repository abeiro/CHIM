<?php

/**
 * Lets a queued dynamic profile request be forced: "Force update" runs even when the NPC has few new events.
 *
 * core_npc_biography_request.forced is false for "Update profile now", which
 * the worker skips when fewer than biography.dynamic.min_update_events new
 * events came since the last update, and true for "Force update", which
 * ignores that check. Existing requests stay unforced.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261207160000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Mark queued dynamic profile requests that ignore the fewest-events check';
    }

    /**
     * Adds the forced column. Running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_biography_request ADD COLUMN IF NOT EXISTS forced BOOLEAN DEFAULT FALSE NOT NULL');
    }

    /**
     * Removes the forced column; queued requests stay as ordinary ones.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_npc_biography_request DROP COLUMN IF EXISTS forced');
    }
}

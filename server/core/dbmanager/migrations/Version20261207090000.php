<?php

/**
 * Adds the Gameplay Dynamic Oghma phase 2 cursors to core_oghma_gameplay_state.
 *
 * last_bgl_encounter_id and last_bgl_letter_id are how far the worker has read
 * Background Life fights and letters; last_party is the party it saw on the
 * last event it read, so a follower joining or leaving is noticed across
 * batches. Every column is added only when missing, with a default, so a fresh
 * install and an upgrade end the same and existing rows keep their cursors.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261207090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the Background Life and party cursors of Gameplay Dynamic Oghma to core_oghma_gameplay_state';
    }

    /**
     * Adds the three columns when missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_oghma_gameplay_state ADD COLUMN IF NOT EXISTS last_bgl_encounter_id BIGINT NOT NULL DEFAULT 0');
        $this->addSql('ALTER TABLE core_oghma_gameplay_state ADD COLUMN IF NOT EXISTS last_bgl_letter_id BIGINT NOT NULL DEFAULT 0');
        $this->addSql("ALTER TABLE core_oghma_gameplay_state ADD COLUMN IF NOT EXISTS last_party JSONB NOT NULL DEFAULT '[]'");
        $this->addSql('ALTER TABLE core_oghma_gameplay_state DROP CONSTRAINT IF EXISTS core_oghma_gameplay_state_bgl_cursor');
        $this->addSql(
            'ALTER TABLE core_oghma_gameplay_state ADD CONSTRAINT core_oghma_gameplay_state_bgl_cursor '
            . "CHECK (last_bgl_encounter_id >= 0 AND last_bgl_letter_id >= 0 AND jsonb_typeof(last_party) = 'array')"
        );
    }

    /**
     * Removes the three columns.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_oghma_gameplay_state DROP CONSTRAINT IF EXISTS core_oghma_gameplay_state_bgl_cursor');
        $this->addSql('ALTER TABLE core_oghma_gameplay_state DROP COLUMN IF EXISTS last_party');
        $this->addSql('ALTER TABLE core_oghma_gameplay_state DROP COLUMN IF EXISTS last_bgl_letter_id');
        $this->addSql('ALTER TABLE core_oghma_gameplay_state DROP COLUMN IF EXISTS last_bgl_encounter_id');
    }
}

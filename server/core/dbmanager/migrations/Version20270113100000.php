<?php

/**
 * Adds the daily rumor scanner's marker: one row per playthrough and scanned game day.
 *
 * core_oghma_rumor_scan records that a game day of a playthrough was scanned
 * and how many rumors it proposed. It points at the day's last event
 * (cascade), so loading a save from before that event removes the marker
 * with the day's rumors, and the day is scanned again once played anew.
 *
 * Additive and guarded: a fresh install and an upgrade end the same, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270113100000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_oghma_rumor_scan, the daily rumor scanner marker';
    }

    /**
     * Creates the marker table and its event index when missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_rumor_scan ('
            . 'playthrough_id UUID NOT NULL, '
            . 'game_day BIGINT NOT NULL, '
            . 'event_id BIGINT NOT NULL, '
            . 'rumors SMALLINT NOT NULL DEFAULT 0, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_oghma_rumor_scan_pkey PRIMARY KEY (playthrough_id, game_day), '
            . 'CONSTRAINT core_oghma_rumor_scan_rumors CHECK (rumors >= 0 AND game_day >= 0), '
            . 'CONSTRAINT core_oghma_rumor_scan_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_oghma_rumor_scan_event_fk FOREIGN KEY (event_id) REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_oghma_rumor_scan_event_idx ON core_oghma_rumor_scan (event_id)');
    }

    /**
     * Drops the marker table; the scanner's rumors stay as ordinary rumors.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_oghma_rumor_scan');
    }
}

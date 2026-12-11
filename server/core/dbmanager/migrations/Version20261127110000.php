<?php

/**
 * Creates core_skyrim_stat_snapshot, one newest journal-stat snapshot per playthrough.
 *
 * The row stores the load session it was taken from. Reads keep it only while
 * that session is still the playthrough's current load. The counter names and
 * the range 0..2147483647 are the same ones SkyrimStatsReport accepts.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127110000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_skyrim_stat_snapshot for one journal-stat snapshot per playthrough';
    }

    /**
     * Creates the table. The playthrough key removes the snapshot with the playthrough.
     *
     * counters is a JSON object. SkyrimStatsReport is what requires the exact
     * journal labels and the whole-number range before a row is written.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE core_skyrim_stat_snapshot ('
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'captured_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . "counters JSONB NOT NULL CHECK (jsonb_typeof(counters) = 'object'), "
            . 'CONSTRAINT core_skyrim_stat_snapshot_pkey PRIMARY KEY (playthrough_id), '
            . 'CONSTRAINT core_skyrim_stat_snapshot_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE)'
        );
    }

    /**
     * Drops the table. It holds only the latest reported counters.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_skyrim_stat_snapshot');
    }
}

<?php

/**
 * Lets one author keep separate automatic-diary grants, and lets a stored entry say it followed a sleep.
 *
 * A consent row that already exists is party_wait. Its destination digest, consent id and other
 * stored fields are left as they are. nearby_wait and nearby_sleep can then be granted beside it.
 * The connector, author and profile triggers are unchanged, so a change they already notice still
 * deletes every scope of that grant. An entry may be after_wait, as every current row is, or after_sleep.
 * One author still has one entry per wait id.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128221500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Scope automatic diary consent by party_wait, nearby_wait and nearby_sleep, and allow after_sleep entries';
    }

    /**
     * Adds the consent scope and widens entry provenance. Running it again changes nothing further.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "ALTER TABLE core_wait_diary_consent ADD COLUMN IF NOT EXISTS scope TEXT NOT NULL DEFAULT 'party_wait'"
        );
        $this->addSql(
            'DO $migration$ BEGIN '
            . 'IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = \'core_wait_diary_consent_scope\' '
            . 'AND conrelid = \'core_wait_diary_consent\'::regclass) THEN '
            . 'ALTER TABLE core_wait_diary_consent ADD CONSTRAINT core_wait_diary_consent_scope '
            . 'CHECK (scope IN (\'party_wait\', \'nearby_wait\', \'nearby_sleep\')); '
            . 'END IF; END $migration$'
        );
        $this->addSql(
            'DO $migration$ BEGIN '
            . 'IF NOT EXISTS (SELECT 1 FROM pg_constraint c '
            . 'JOIN pg_attribute a ON a.attrelid = c.conrelid AND a.attnum = ANY (c.conkey) '
            . 'WHERE c.conname = \'core_wait_diary_consent_pkey\' '
            . 'AND c.conrelid = \'core_wait_diary_consent\'::regclass AND a.attname = \'scope\') THEN '
            . 'ALTER TABLE core_wait_diary_consent DROP CONSTRAINT IF EXISTS core_wait_diary_consent_pkey; '
            . 'ALTER TABLE core_wait_diary_consent ADD CONSTRAINT core_wait_diary_consent_pkey '
            . 'PRIMARY KEY (playthrough_id, character_id, scope); '
            . 'END IF; END $migration$'
        );
        $this->addSql('ALTER TABLE core_wait_diary DROP CONSTRAINT IF EXISTS core_wait_diary_provenance');
        $this->addSql(
            'ALTER TABLE core_wait_diary ADD CONSTRAINT core_wait_diary_provenance '
            . 'CHECK (provenance IN (\'after_wait\', \'after_sleep\'))'
        );
    }

    /**
     * Refuses a rollback that would discard scoped grants or sleep entries.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Scoped diary consent and recorded sleep diaries must be preserved.');
    }
}

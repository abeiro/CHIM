<?php

/**
 * Lets core_come_closer_issued record toast as well as come_closer.
 *
 * Rows already in the table were come_closer issues. They stay, with action
 * come_closer. A toast issue is a different action on the same timeline, so
 * one hold does not block the other. A save or load still deletes every
 * action's rows after the restored point. Running this again changes nothing
 * once the column and check are in place.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127210000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record toast issues beside come_closer without dropping existing rows';
    }

    /**
     * Adds the action column, keeps every existing row as come_closer, and indexes by action.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_come_closer_issued ADD COLUMN IF NOT EXISTS action TEXT');
        $this->addSql("UPDATE core_come_closer_issued SET action = 'come_closer' WHERE action IS NULL");
        $this->addSql("ALTER TABLE core_come_closer_issued ALTER COLUMN action SET DEFAULT 'come_closer'");
        $this->addSql('ALTER TABLE core_come_closer_issued ALTER COLUMN action SET NOT NULL');
        $this->addSql('ALTER TABLE core_come_closer_issued DROP CONSTRAINT IF EXISTS core_come_closer_issued_action');
        $this->addSql(
            'ALTER TABLE core_come_closer_issued ADD CONSTRAINT core_come_closer_issued_action CHECK '
            . "(action IN ('come_closer', 'toast'))"
        );
        $this->addSql('DROP INDEX IF EXISTS core_come_closer_issued_actor_idx');
        $this->addSql(
            'CREATE INDEX core_come_closer_issued_actor_idx '
            . 'ON core_come_closer_issued (playthrough_id, character_id, action, gamets DESC)'
        );
    }

    /**
     * Restores the original schema when there are no Toast issues to lose.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_come_closer_issued IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_come_closer_issued WHERE action = 'toast') THEN "
            . "RAISE EXCEPTION 'Toast issues prevent action cooldown rollback'; "
            . 'END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_come_closer_issued DROP CONSTRAINT IF EXISTS core_come_closer_issued_action');
        $this->addSql('ALTER TABLE core_come_closer_issued DROP COLUMN IF EXISTS action');
        $this->addSql('DROP INDEX IF EXISTS core_come_closer_issued_actor_idx');
        $this->addSql(
            'CREATE INDEX core_come_closer_issued_actor_idx '
            . 'ON core_come_closer_issued (playthrough_id, character_id, gamets DESC)'
        );
    }
}

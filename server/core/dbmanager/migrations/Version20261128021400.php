<?php

/**
 * Lets core_come_closer_issued record follow_actor beside the earlier cooldown actions.
 *
 * Rows already in the table stay. Those actions remain valid, and a Targeted Follow
 * issue is a different action on the same timeline, so one hold does not block
 * another. A save or load still deletes every action's rows after the restored
 * point. Running this again changes nothing once the check already allows
 * follow_actor. Downgrade refuses while any Targeted Follow row remains and otherwise
 * restores the previous check without deleting older rows.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128021400 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record follow_actor issues beside the earlier cooldown actions without dropping existing rows';
    }

    /**
     * Widens the action check so a published Targeted Follow can be stored. Existing rows stay as they are.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_come_closer_issued DROP CONSTRAINT IF EXISTS core_come_closer_issued_action');
        $this->addSql(
            'ALTER TABLE core_come_closer_issued ADD CONSTRAINT core_come_closer_issued_action CHECK '
            . "(action IN ('come_closer', 'toast', 'follow_player', 'wait_here', 'use_soulgaze', 'follow_actor'))"
        );
    }

    /**
     * Restores the previous action check when there are no Targeted Follow issues to lose.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_come_closer_issued IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_come_closer_issued WHERE action = 'follow_actor') THEN "
            . "RAISE EXCEPTION 'Targeted Follow issues prevent action cooldown rollback'; "
            . 'END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_come_closer_issued DROP CONSTRAINT IF EXISTS core_come_closer_issued_action');
        $this->addSql(
            'ALTER TABLE core_come_closer_issued ADD CONSTRAINT core_come_closer_issued_action CHECK '
            . "(action IN ('come_closer', 'toast', 'follow_player', 'wait_here', 'use_soulgaze'))"
        );
    }
}

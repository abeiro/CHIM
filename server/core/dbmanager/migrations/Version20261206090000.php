<?php

/**
 * Lets core_come_closer_issued record open_inventory beside the earlier cooldown actions.
 *
 * One open_inventory row holds the inventory menu and the gift menu of that NPC. Existing
 * rows stay. Running this again changes nothing once the check already allows open_inventory.
 * Downgrade refuses while any of those rows remains and otherwise restores the previous check.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261206090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record open_inventory issues beside the earlier cooldown actions without dropping existing rows';
    }

    /**
     * Widens the action check so a published inventory or gift menu can be stored. Existing rows stay as they are.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_come_closer_issued DROP CONSTRAINT IF EXISTS core_come_closer_issued_action');
        $this->addSql(
            'ALTER TABLE core_come_closer_issued ADD CONSTRAINT core_come_closer_issued_action CHECK '
            . "(action IN ('come_closer', 'toast', 'follow_player', 'wait_here', 'use_soulgaze', 'follow_actor', 'open_inventory'))"
        );
    }

    /**
     * Restores the previous action check when there are no menu issues to lose.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('LOCK TABLE core_come_closer_issued IN SHARE ROW EXCLUSIVE MODE');
        $this->addSql(
            'DO $$ BEGIN '
            . "IF EXISTS (SELECT 1 FROM core_come_closer_issued WHERE action = 'open_inventory') THEN "
            . "RAISE EXCEPTION 'Inventory menu issues prevent action cooldown rollback'; "
            . 'END IF; END $$'
        );
        $this->addSql('ALTER TABLE core_come_closer_issued DROP CONSTRAINT IF EXISTS core_come_closer_issued_action');
        $this->addSql(
            'ALTER TABLE core_come_closer_issued ADD CONSTRAINT core_come_closer_issued_action CHECK '
            . "(action IN ('come_closer', 'toast', 'follow_player', 'wait_here', 'use_soulgaze', 'follow_actor'))"
        );
    }
}

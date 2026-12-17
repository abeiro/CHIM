<?php

/**
 * Lets core_plugin_request take the push kind 'core_event' (plugin API 2.1).
 *
 * chim announces its own happenings (memories, diary entries, relationship changes, NPC plans) to the game for the
 * plugins that list them in "game_events", one plugin.core_event push each, stored like every other push so they
 * share the rate checks and the delayed sends. Running it again, or on a fresh install, changes nothing. down()
 * deletes the stored core_event rows and narrows the check again.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270216090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Allow core_plugin_request kind 'core_event' (plugin API 2.1)";
    }

    /**
     * Widens the kind check. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_plugin_request DROP CONSTRAINT IF EXISTS core_plugin_request_kind_check');
        $this->addSql('ALTER TABLE core_plugin_request ADD CONSTRAINT core_plugin_request_kind_check '
            . "CHECK (kind IN ('notify', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt', 'letter', 'director', 'core_event'))");
    }

    /**
     * Deletes the core_event rows and narrows the kind check again. Safe to run again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_plugin_request WHERE kind = 'core_event'");
        $this->addSql('ALTER TABLE core_plugin_request DROP CONSTRAINT IF EXISTS core_plugin_request_kind_check');
        $this->addSql('ALTER TABLE core_plugin_request ADD CONSTRAINT core_plugin_request_kind_check '
            . "CHECK (kind IN ('notify', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt', 'letter', 'director'))");
    }
}

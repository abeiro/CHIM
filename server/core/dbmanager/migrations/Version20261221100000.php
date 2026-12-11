<?php

/**
 * Removes the extension comment push of extension API 1 (game()->comment(), ext.comment) and its queued events.
 *
 * Extension API 2 has one turn pipeline: game()->startTurn() with a length, and turns the game asks for itself.
 * Stored comment pushes are deleted, core_extension_request no longer takes the kind 'comment', and queued
 * extension.comment.completed events, which nothing can deliver any more, are deleted. Running it again, or on a
 * fresh install, changes nothing. down() lets the table take the kind again; the deleted rows stay gone.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261221100000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Drop core_extension_request kind 'comment' and queued extension.comment.completed events (extension API 2)";
    }

    /**
     * Deletes the comment rows and events, then narrows the kind check. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_extension_request WHERE kind = 'comment'");
        $this->addSql("DELETE FROM core_extension_events WHERE hook = 'extension.comment.completed'");
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt', 'letter', 'director'))");
    }

    /**
     * Lets the table take the kind 'comment' again. Safe to run again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt', 'letter', 'director'))");
    }
}

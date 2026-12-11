<?php

/**
 * Lets core_extension_request hold extension API 1.12's letter push (game()->giveLetter(), ext.letter).
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261216090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Allow core_extension_request kind 'letter'";
    }

    /**
     * Replaces the kind check with one that also accepts letter.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt', 'letter'))");
    }

    /**
     * Removes the letter rows and restores the previous check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_extension_request WHERE kind = 'letter'");
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt'))");
    }
}

<?php

/**
 * Lets core_extension_request hold the two pushes of extension API 1.8: say (a fixed line) and interrupt (a speech stop).
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261213090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Allow core_extension_request kinds 'say' and 'interrupt'";
    }

    /**
     * Replaces the kind check with one that also accepts say and interrupt.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt'))");
    }

    /**
     * Removes the say and interrupt rows and restores the previous check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_extension_request WHERE kind IN ('say', 'interrupt')");
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override'))");
    }
}

<?php

/**
 * Lets an extension start a Director scene (extension API 1.13): core_extension_request takes the push kind
 * 'director', and core_director_moment the source 'extension'.
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261217090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Allow core_extension_request kind 'director' and core_director_moment source 'extension'";
    }

    /**
     * Replaces both checks with ones that also accept the extension Director scene.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt', 'letter', 'director'))");
        $this->addSql('ALTER TABLE core_director_moment DROP CONSTRAINT IF EXISTS core_director_moment_source');
        $this->addSql('ALTER TABLE core_director_moment ADD CONSTRAINT core_director_moment_source '
            . "CHECK (source IN ('rule', 'judgement', 'extension'))");
    }

    /**
     * Removes the extension Director rows and restores the previous checks.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_extension_request WHERE kind = 'director'");
        $this->addSql('ALTER TABLE core_extension_request DROP CONSTRAINT IF EXISTS core_extension_request_kind_check');
        $this->addSql('ALTER TABLE core_extension_request ADD CONSTRAINT core_extension_request_kind_check '
            . "CHECK (kind IN ('notify', 'comment', 'turn', 'action', 'mod_event', 'override', 'say', 'interrupt', 'letter'))");
        $this->addSql("DELETE FROM core_director_moment WHERE source = 'extension'");
        $this->addSql('ALTER TABLE core_director_moment DROP CONSTRAINT IF EXISTS core_director_moment_source');
        $this->addSql('ALTER TABLE core_director_moment ADD CONSTRAINT core_director_moment_source '
            . "CHECK (source IN ('rule', 'judgement'))");
    }
}

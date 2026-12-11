<?php

/**
 * Lets core_bgl_task hold explicit letter requests from the Background Life UI.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128030700 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow kind letter in core_bgl_task for explicit Background Life letter requests';
    }

    /**
     * Widens the kind check to manual_run, order, inception and letter.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_bgl_task DROP CONSTRAINT IF EXISTS core_bgl_task_kind_check');
        $this->addSql("ALTER TABLE core_bgl_task ADD CONSTRAINT core_bgl_task_kind_check CHECK (kind IN ('manual_run', 'order', 'inception', 'letter'))");
    }

    /**
     * Removes the letter requests and restores the manual_run, order and inception check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_bgl_task WHERE kind = 'letter'");
        $this->addSql('ALTER TABLE core_bgl_task DROP CONSTRAINT IF EXISTS core_bgl_task_kind_check');
        $this->addSql("ALTER TABLE core_bgl_task ADD CONSTRAINT core_bgl_task_kind_check CHECK (kind IN ('manual_run', 'order', 'inception'))");
    }
}

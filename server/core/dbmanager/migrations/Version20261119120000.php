<?php

/**
 * Lets core_bgl_task hold standing orders: orders the player gave a Background Life companion.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261119120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow kind order in core_bgl_task for standing orders of Background Life companions';
    }

    /**
     * Widens the kind check to manual_run and order.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_bgl_task DROP CONSTRAINT IF EXISTS core_bgl_task_kind_check');
        $this->addSql("ALTER TABLE public.core_bgl_task ADD CONSTRAINT core_bgl_task_kind_check CHECK (kind IN ('manual_run', 'order'))");
    }

    /**
     * Removes the orders and restores the manual_run-only check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM public.core_bgl_task WHERE kind = 'order'");
        $this->addSql('ALTER TABLE public.core_bgl_task DROP CONSTRAINT IF EXISTS core_bgl_task_kind_check');
        $this->addSql("ALTER TABLE public.core_bgl_task ADD CONSTRAINT core_bgl_task_kind_check CHECK (kind IN ('manual_run'))");
    }
}

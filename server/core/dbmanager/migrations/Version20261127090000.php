<?php

/**
 * Lets core_bgl_task hold inceptions: thoughts the player plants in a Background Life NPC from the UI.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Allow kind inception in core_bgl_task for thoughts planted in Background Life NPCs';
    }

    /**
     * Widens the kind check to manual_run, order and inception.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_bgl_task DROP CONSTRAINT IF EXISTS core_bgl_task_kind_check');
        $this->addSql("ALTER TABLE public.core_bgl_task ADD CONSTRAINT core_bgl_task_kind_check CHECK (kind IN ('manual_run', 'order', 'inception'))");
    }

    /**
     * Removes the inceptions and restores the manual_run and order check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM public.core_bgl_task WHERE kind = 'inception'");
        $this->addSql('ALTER TABLE public.core_bgl_task DROP CONSTRAINT IF EXISTS core_bgl_task_kind_check');
        $this->addSql("ALTER TABLE public.core_bgl_task ADD CONSTRAINT core_bgl_task_kind_check CHECK (kind IN ('manual_run', 'order'))");
    }
}

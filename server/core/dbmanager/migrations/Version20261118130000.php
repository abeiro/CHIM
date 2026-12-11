<?php

/**
 * Creates the Background Life inner-life tables: runs, diary entries, letters and tasks.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261118130000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_bgl_run, core_bgl_diary, core_bgl_letter and core_bgl_task for Background Life';
    }

    /**
     * Creates the four tables with the checks a mapping cannot express. Each belongs to the timeline.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE public.core_bgl_run ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, character_id INT NOT NULL, gamets BIGINT NOT NULL, '
            . 'slot BIGINT NOT NULL, '
            . "mode TEXT NOT NULL CHECK (mode IN ('standard', 'daily')), "
            . "trigger TEXT NOT NULL CHECK (trigger IN ('schedule', 'manual')), "
            . "status TEXT NOT NULL CHECK (status IN ('done', 'invalid')), "
            . 'thought TEXT NULL, error TEXT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
        $this->addSql('CREATE INDEX core_bgl_run_npc_idx ON public.core_bgl_run (playthrough_id, character_id, gamets)');

        $this->addSql('CREATE TABLE public.core_bgl_diary ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, character_id INT NOT NULL, gamets BIGINT NOT NULL, '
            . 'run_id BIGINT NULL, location_id BIGINT NULL, text TEXT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
        $this->addSql('CREATE INDEX core_bgl_diary_npc_idx ON public.core_bgl_diary (playthrough_id, character_id, gamets)');

        $this->addSql('CREATE TABLE public.core_bgl_letter ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, gamets BIGINT NOT NULL, '
            . 'author_character_id INT NULL, recipient_character_id INT NULL, '
            . 'title TEXT NOT NULL, body TEXT NOT NULL, '
            . "delivery TEXT NOT NULL DEFAULT 'stored' CHECK (delivery IN ('stored', 'delivered', 'read')), "
            . 'run_id BIGINT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_bgl_letter_people_check CHECK (author_character_id IS NOT NULL OR recipient_character_id IS NOT NULL))');
        $this->addSql('CREATE INDEX core_bgl_letter_time_idx ON public.core_bgl_letter (playthrough_id, gamets)');

        $this->addSql('CREATE TABLE public.core_bgl_task ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, character_id INT NOT NULL, gamets BIGINT NOT NULL, '
            . "kind TEXT NOT NULL CHECK (kind IN ('manual_run')), "
            . "args JSONB NOT NULL DEFAULT '{}'::jsonb, "
            . "state TEXT NOT NULL DEFAULT 'pending' CHECK (state IN ('pending', 'done', 'cancelled')), "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'done_at TIMESTAMP(6) WITH TIME ZONE NULL)');
        $this->addSql('CREATE INDEX core_bgl_task_pending_idx ON public.core_bgl_task (playthrough_id, state, character_id)');
    }

    /**
     * Drops the four tables.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_bgl_task');
        $this->addSql('DROP TABLE public.core_bgl_letter');
        $this->addSql('DROP TABLE public.core_bgl_diary');
        $this->addSql('DROP TABLE public.core_bgl_run');
    }
}

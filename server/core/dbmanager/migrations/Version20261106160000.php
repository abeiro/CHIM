<?php

/**
 * Adds core_npc.voicefilter, a nullable text column beside voiceid.
 *
 * It holds the name of a voice filter chosen for the NPC. Nothing reads it
 * yet; it is stored and edited like any other NPC text column. Existing rows
 * get NULL. A column already present is left as it is, so the step runs
 * again harmlessly.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261106160000 extends AbstractMigration
{
    /**
     * Adds the column with no default.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_npc ADD COLUMN IF NOT EXISTS voicefilter TEXT DEFAULT NULL');
    }

    /**
     * Drops the column.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_npc DROP COLUMN IF EXISTS voicefilter');
    }
}

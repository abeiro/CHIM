<?php

/** Records registration-time biography application without rewinding it on save loads. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261114020000 extends AbstractMigration
{
    /** Couples each application to its NPC while retaining its recoverable template. */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_npc_biography_application ('
            . 'character_id INT PRIMARY KEY REFERENCES public.core_npc(character_id) ON DELETE CASCADE, '
            . 'template_id VARCHAR(36) NOT NULL REFERENCES public.core_npc_biography_template(id), '
            . 'template_revision INT NOT NULL CHECK (template_revision > 0), report JSONB NOT NULL)');
    }

    /** Keeps application history rather than silently allowing future reapplication. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Biography application history must be preserved.');
    }
}

<?php

/** Adds the authored biography store without changing bundled biographies or NPCs. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261114010000 extends AbstractMigration
{
    /** Keeps authored templates across save/load and supports safe repeated setup. */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_npc_biography_template ('
            . 'id VARCHAR(36) PRIMARY KEY, name VARCHAR(128) NOT NULL, name_key VARCHAR(128) NOT NULL, '
            . 'target_key VARCHAR(64) DEFAULT NULL, revision INT NOT NULL, enabled INT NOT NULL, deleted INT NOT NULL, '
            . 'document JSONB NOT NULL, CONSTRAINT core_npc_bio_template_revision CHECK (revision > 0), '
            . 'CONSTRAINT core_npc_bio_template_flags CHECK (enabled IN (0,1) AND deleted IN (0,1)), '
            . 'CONSTRAINT core_npc_bio_template_name_key UNIQUE (name_key))');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_npc_bio_template_target_idx ON public.core_npc_biography_template (target_key)');
        $this->addSql('CREATE UNIQUE INDEX IF NOT EXISTS core_npc_bio_template_active_target ON public.core_npc_biography_template (target_key) WHERE enabled = 1 AND deleted = 0');
    }

    /** Refuses a rollback that would permanently discard authored data. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Export authored biography templates before planning a destructive rollback.');
    }
}

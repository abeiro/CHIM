<?php

/** Preserves whether a previous prompt value was an addition or replacement. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127191600 extends AbstractMigration
{
    /** Names the previous-wording upgrade in migration status. */
    public function getDescription(): string
    {
        return 'Preserve legacy addition semantics when restoring previous prompt wording';
    }

    /** Retains existing values and records the mode for subsequent restores. */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE public.core_prompt_template_override ADD COLUMN previous_wording_mode TEXT "
            . "CHECK (previous_wording_mode IN ('append', 'replace'))");
        $this->addSql('UPDATE public.core_prompt_template_override SET previous_wording_mode = wording_mode '
            . 'WHERE previous_addition IS NOT NULL');
    }

    /** Keeps the previous text available if the schema is downgraded. */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_prompt_template_override DROP COLUMN previous_wording_mode');
    }
}

<?php

/** Extends the prompt wording table while retaining the first-meeting additions already saved. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127191500 extends AbstractMigration
{
    /** Names the prompt wording upgrade in migration status. */
    public function getDescription(): string
    {
        return 'Support independently editable prompt wording and preserve previous additions';
    }

    /** Expands stable IDs and marks all existing rows with their original append behavior. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_prompt_template_override '
            . 'DROP CONSTRAINT IF EXISTS core_prompt_template_override_template_id_check, '
            . 'DROP CONSTRAINT IF EXISTS core_prompt_template_override_addition_check, '
            . 'DROP CONSTRAINT IF EXISTS core_prompt_template_override_previous_addition_check, '
            . "ADD COLUMN wording_mode TEXT NOT NULL DEFAULT 'append' CHECK (wording_mode IN ('append', 'replace')), "
            . "ADD CONSTRAINT core_prompt_template_override_id_check CHECK (template_id ~ '^[a-z][a-z0-9_]{0,79}$'), "
            . 'ADD CONSTRAINT core_prompt_template_override_wording_length_check CHECK (addition IS NULL OR char_length(addition) BETWEEN 1 AND 4000), '
            . 'ADD CONSTRAINT core_prompt_template_override_previous_length_check CHECK (previous_addition IS NULL OR char_length(previous_addition) BETWEEN 1 AND 4000)');
    }

    /** Avoids dropping new authored wording during a schema rollback. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Expanded prompt wording may contain author changes.');
    }
}

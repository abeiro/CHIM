<?php

/**
 * Creates core_prompt_template_override: the server-wide additions to the first_meeting and new_acquaintance templates.
 *
 * One row per template, written only by PromptTemplateOverrides; no row is
 * seeded, so every template starts with its shipped text at revision zero.
 * Running it on a database that already has the table changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261122161500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_prompt_template_override for Prompts Manager additions';
    }

    /**
     * Creates the table when it is missing; the checks repeat the limits PromptTemplateOverrides enforces.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS public.core_prompt_template_override ('
            . "template_id TEXT PRIMARY KEY CHECK (template_id IN ('first_meeting', 'new_acquaintance')), "
            . 'addition TEXT NULL CHECK (addition IS NULL OR char_length(addition) BETWEEN 1 AND 1000), '
            . 'previous_addition TEXT NULL CHECK (previous_addition IS NULL OR char_length(previous_addition) BETWEEN 1 AND 1000), '
            . 'revision BIGINT NOT NULL CHECK (revision > 0), '
            . 'contract_version INT NOT NULL CHECK (contract_version > 0), '
            . "shipped_digest TEXT NOT NULL CHECK (shipped_digest ~ '^[0-9a-f]{64}$'), "
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP)');
    }

    /**
     * Drops the table and every stored addition.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_prompt_template_override');
    }
}

<?php

/**
 * Adds the Turbo switch to LLM connectors and turns it on for the OpenRouter chat connectors.
 *
 * Turbo sends a streamed reply to several upstream providers of the same model at once
 * and keeps the first one that answers. It is on for every connector on OpenRouter's
 * chat endpoint that exists when the column is added, which includes the connectors
 * this server installs; decision connectors and every other service start with it off.
 * The switch is set only when the column is created, so running it again changes nothing
 * and never turns Turbo back on for a connector where it was turned off.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261229090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the Turbo switch to LLM connectors, on for OpenRouter chat connectors';
    }

    /**
     * Creates the column and, only when it is new, switches Turbo on for OpenRouter chat connectors.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            DO $do$
            BEGIN
                IF NOT EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = current_schema()
                    AND table_name = 'core_llm_connector' AND column_name = 'turbo') THEN
                    EXECUTE format('ALTER TABLE %I.core_llm_connector ADD COLUMN turbo INTEGER NOT NULL DEFAULT 0', current_schema());
                    EXECUTE format('UPDATE %I.core_llm_connector SET turbo = 1 '
                        || 'WHERE lower(trim(driver)) = ''openrouterjson'' '
                        || 'AND trim(url) = ''https://openrouter.ai/api/v1/chat/completions'' '
                        || 'AND lower(trim(coalesce(model, ''''))) NOT IN (''typesafe/jev-router'', ''typesafe/jev-1.13'')',
                        current_schema());
                END IF;
            END
            $do$
            SQL);
    }

    /**
     * Removes the column; every connector goes back to a single provider.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_llm_connector DROP COLUMN IF EXISTS turbo');
    }
}

<?php

/**
 * Lets an authored Oghma row say who knows it, be offered on every line, and be one of several versions of a fact.
 *
 * known_by_races and known_by_factions are the optional "who knows this"
 * condition. always_include offers the row on every line to the NPCs who
 * qualify. version_key groups custom-only rows into versions of one fact and
 * version_priority orders them. Existing rows take no condition, false, no
 * key and 0, which is exactly how they behaved before.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261120214500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add conditions, always-include and keyed versions to core_oghma_custom';
    }

    /**
     * Adds the five columns, the priority range check and the two partial indexes; safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_oghma_custom '
            . 'ADD COLUMN IF NOT EXISTS known_by_races TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS known_by_factions TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS always_include BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'ADD COLUMN IF NOT EXISTS version_key TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS version_priority INTEGER NOT NULL DEFAULT 0'
        );
        $this->addSql('ALTER TABLE public.core_oghma_custom DROP CONSTRAINT IF EXISTS core_oghma_custom_version_priority_check');
        $this->addSql(
            'ALTER TABLE public.core_oghma_custom ADD CONSTRAINT core_oghma_custom_version_priority_check '
            . 'CHECK (version_priority BETWEEN -1000 AND 1000)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_custom_always_idx '
            . 'ON public.core_oghma_custom (version_priority) WHERE always_include'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_custom_version_key_idx '
            . 'ON public.core_oghma_custom (version_key) WHERE version_key IS NOT NULL'
        );
    }

    /**
     * Removes the indexes, the check and the five columns; authored text and tags are kept.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS public.core_oghma_custom_version_key_idx');
        $this->addSql('DROP INDEX IF EXISTS public.core_oghma_custom_always_idx');
        $this->addSql('ALTER TABLE public.core_oghma_custom DROP CONSTRAINT IF EXISTS core_oghma_custom_version_priority_check');
        $this->addSql(
            'ALTER TABLE public.core_oghma_custom '
            . 'DROP COLUMN IF EXISTS version_priority, '
            . 'DROP COLUMN IF EXISTS version_key, '
            . 'DROP COLUMN IF EXISTS always_include, '
            . 'DROP COLUMN IF EXISTS known_by_factions, '
            . 'DROP COLUMN IF EXISTS known_by_races'
        );
    }
}

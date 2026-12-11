<?php

/**
 * Adds to core_memory how a memory felt, how much it mattered and what kind of event it was.
 *
 * Memories stored before this keep the defaults, which count as neutral when memories are ranked.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261120170000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add emotion, importance and memory_type to core_memory';
    }

    /**
     * Adds the three columns; running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE public.core_memory ADD COLUMN IF NOT EXISTS emotion TEXT NOT NULL DEFAULT '', "
            . 'ADD COLUMN IF NOT EXISTS importance DOUBLE PRECISION NOT NULL DEFAULT 0.5, '
            . "ADD COLUMN IF NOT EXISTS memory_type TEXT NOT NULL DEFAULT 'experience'");
    }

    /**
     * Drops the three columns.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_memory DROP COLUMN IF EXISTS emotion, DROP COLUMN IF EXISTS importance, '
            . 'DROP COLUMN IF EXISTS memory_type');
    }
}

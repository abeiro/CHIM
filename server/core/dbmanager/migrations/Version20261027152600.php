<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Corrects the reported plugin name column spelling.
 *
 * Databases created before Version20261027150000 was fixed still have the
 * misspelled column. New databases already get the correct name from that
 * migration, so the rename only runs when the old column is present.
 */
final class Version20261027152600 extends AbstractMigration
{
    /**
     * Renames reportedl_name to reported_name when the misspelled column exists.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "DO $$ BEGIN "
            . "IF EXISTS (SELECT 1 FROM information_schema.columns "
            . "WHERE table_schema = 'public' AND table_name = 'core_plugins' "
            . "AND column_name = 'reportedl_name') THEN "
            . "ALTER TABLE public.core_plugins RENAME COLUMN reportedl_name TO reported_name; "
            . "END IF; "
            . "END $$"
        );
    }

    /**
     * Keeps the correct column name, because Version20261027150000 now creates it.
     *
     * Restoring the misspelling would leave the schema that migration describes
     * out of step with the table, so there is nothing to undo here.
     */
    public function down(Schema $schema): void
    {
    }
}

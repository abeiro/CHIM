<?php

/**
 * Renames the game load-order table core_plugins to core_game_files, so "plugin" can mean a server plugin.
 *
 * The rows, the canonical_name primary key and the foreign keys from
 * core_npc_actor (plugin, base_plugin) follow the table unchanged; only the
 * table, its primary key and its formid_prefix index get the new name. A
 * server plugin's state reason "missing_plugin" (a game file it needs is not
 * loaded) becomes "missing_game_file". Each step checks the current name
 * first, so running it again, or on a fresh install, changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261220090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Rename core_plugins to core_game_files and missing_plugin to missing_game_file';
    }

    /**
     * Renames the table, its key and index, and the stored reason code. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(self::rename('core_plugins', 'core_game_files'));
        $this->addSql(self::reason('missing_plugin', 'missing_game_file'));
    }

    /**
     * Restores the previous names. Safe to run again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(self::reason('missing_game_file', 'missing_plugin'));
        $this->addSql(self::rename('core_game_files', 'core_plugins'));
    }

    /**
     * Builds the block that renames the table, its primary key and its formid_prefix index when the old name exists.
     */
    private static function rename(string $from, string $to): string
    {
        return <<<SQL
            DO \$\$
            BEGIN
                IF to_regclass('public.{$from}') IS NOT NULL AND to_regclass('public.{$to}') IS NULL THEN
                    ALTER TABLE public.{$from} RENAME TO {$to};
                END IF;
                IF EXISTS (SELECT 1 FROM pg_constraint WHERE conname = '{$from}_pkey'
                    AND conrelid = to_regclass('public.{$to}')) THEN
                    ALTER TABLE public.{$to} RENAME CONSTRAINT {$from}_pkey TO {$to}_pkey;
                END IF;
                IF to_regclass('public.{$from}_formid_prefix_idx') IS NOT NULL
                    AND to_regclass('public.{$to}_formid_prefix_idx') IS NULL THEN
                    ALTER INDEX public.{$from}_formid_prefix_idx RENAME TO {$to}_formid_prefix_idx;
                END IF;
            END
            \$\$
            SQL;
    }

    /**
     * Builds the update that moves a server plugin's stored state reason and last error from one code to the other.
     */
    private static function reason(string $from, string $to): string
    {
        return "UPDATE public.core_extensions SET "
            . "state_reason = CASE WHEN state_reason = '{$from}' THEN '{$to}' ELSE state_reason END, "
            . "last_error = CASE WHEN last_error = '{$from}' THEN '{$to}' ELSE last_error END "
            . "WHERE state_reason = '{$from}' OR last_error = '{$from}'";
    }
}

<?php

/**
 * Adds what installing extensions from the game mod needs to core_extensions.
 *
 * source tells where the active copy came from (mod, bundled, manual or
 * linked), folder_hash and store_path name the active copy of a mod extension
 * in the extension store, user_disabled keeps the user's "off" across syncs,
 * state_reason is the short reason code shown to the game, and last_seen_at is
 * the last sync that listed the extension. Rows that exist already came from
 * chevo's own extensions/ folder, so they become "bundled".
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261210120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add source, folder_hash, store_path, user_disabled, state_reason and last_seen_at to core_extensions';
    }

    /**
     * Adds the columns and marks the existing rows as bundled.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "ALTER TABLE public.core_extensions ADD COLUMN IF NOT EXISTS source TEXT NOT NULL DEFAULT 'manual', "
            . 'ADD COLUMN IF NOT EXISTS folder_hash TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS store_path TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS user_disabled BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'ADD COLUMN IF NOT EXISTS state_reason TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS last_seen_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL'
        );
        $this->addSql("UPDATE public.core_extensions SET source = 'bundled' WHERE store_path IS NULL AND source = 'manual'");
    }

    /**
     * Drops the columns again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_extensions DROP COLUMN IF EXISTS source, DROP COLUMN IF EXISTS folder_hash, '
            . 'DROP COLUMN IF EXISTS store_path, DROP COLUMN IF EXISTS user_disabled, '
            . 'DROP COLUMN IF EXISTS state_reason, DROP COLUMN IF EXISTS last_seen_at'
        );
    }
}

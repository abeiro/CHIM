<?php

/**
 * Removes what extension API 2 no longer has: the per-NPC setting overrides and the queued events of removed hooks.
 *
 * core_extensions.npc_settings held the overrides of "per_npc" settings, which API 2 drops. Queued deferred events
 * of npc.registered and relationship.changed could never be delivered again, so they are deleted. Running it again,
 * or on a fresh install, changes nothing. down() brings the empty column back; the deleted events stay gone.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261221090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Drop core_extensions.npc_settings and the queued events of removed extension hooks (extension API 2)';
    }

    /**
     * Drops the column and deletes the undeliverable events. Safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_extensions DROP COLUMN IF EXISTS npc_settings');
        $this->addSql("DELETE FROM core_extension_events WHERE hook IN ('npc.registered', 'relationship.changed')");
    }

    /**
     * Restores the empty column. Safe to run again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_extensions ADD COLUMN IF NOT EXISTS npc_settings JSONB NOT NULL DEFAULT '{}'");
    }
}

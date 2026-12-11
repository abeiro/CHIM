<?php

/**
 * Adds the sparse offer policy of an action next to its metadata overrides.
 *
 * core_action_metadata.policy holds who may be offered the action (NPC names, faction tags and
 * the server-side role check) and its edited cooldown. An empty object keeps every default, so
 * existing rows and fresh installs both start with '{}'. The row's revision covers both columns.
 * It also indexes core_action_offer_capture by NPC, newest first, so the catalog's Offer Preview can
 * read an NPC's latest captured turn without a request ID.
 * Running these statements again changes nothing. A rollback drops the column only while every
 * policy is empty; stored policies are authored configuration.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261205100000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_action_metadata.policy for per-NPC, faction, role and cooldown overrides, and index offer captures by NPC';
    }

    /**
     * Adds the column and its object and size check. A second run leaves both in place.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_action_metadata ADD COLUMN IF NOT EXISTS policy JSONB NOT NULL DEFAULT '{}'::jsonb");
        $this->addSql('ALTER TABLE core_action_metadata DROP CONSTRAINT IF EXISTS core_action_metadata_policy');
        $this->addSql(
            'ALTER TABLE core_action_metadata ADD CONSTRAINT core_action_metadata_policy CHECK ('
            . "jsonb_typeof(policy) = 'object' AND octet_length(policy::text) <= 8000)"
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_action_offer_capture_character_latest '
            . 'ON core_action_offer_capture (character_id, id DESC)'
        );
    }

    /**
     * Drops the column only while no policy is stored.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('core_action_metadata') IS NOT NULL AND EXISTS ("
            . "SELECT 1 FROM information_schema.columns WHERE table_name = 'core_action_metadata' AND column_name = 'policy') THEN "
            . 'LOCK TABLE core_action_metadata IN SHARE ROW EXCLUSIVE MODE; '
            . "IF EXISTS (SELECT 1 FROM core_action_metadata WHERE policy <> '{}'::jsonb) THEN "
            . "RAISE EXCEPTION 'Action policies are stored and are not dropped by a rollback'; "
            . 'END IF; END IF; END $$'
        );
        $this->addSql('DROP INDEX IF EXISTS core_action_offer_capture_character_latest');
        $this->addSql('ALTER TABLE core_action_metadata DROP CONSTRAINT IF EXISTS core_action_metadata_policy');
        $this->addSql('ALTER TABLE core_action_metadata DROP COLUMN IF EXISTS policy');
    }
}

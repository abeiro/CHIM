<?php

/**
 * Lets an API badge use a DwemerDistro global API key instead of its own local value.
 *
 * A badge keeps its ID, label and local api_key. shared_key_id is the global key
 * it refers to (null: the badge uses its local value); shared_provider is the
 * provider that key was bound for, set and cleared together with it. revision
 * changes with every source switch, local edit and connector assignment change,
 * so guarded writes refuse a stale preview. chevo_key_references is the exact
 * unfiltered projection DwemerDistro Core reads to count the badges holding a
 * global key. Connector foreign keys become RESTRICT, so a badge still used by a
 * connector is never deleted and a concurrent assignment and delete cannot leave
 * a connector without its badge. Existing badges stay local with their values.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261123100000 extends AbstractMigration
{
    private const CONNECTOR_TABLES = ['core_tts_connector', 'core_llm_connector', 'core_itt_connector', 'core_stt_connector'];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add global key references and revisions to core_api_badge, its Core reference view and RESTRICT badge foreign keys';
    }

    /**
     * Adds the columns, the view and the stricter foreign keys; safe to run again.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_api_badge '
            . 'ADD COLUMN IF NOT EXISTS shared_key_id UUID NULL, '
            . 'ADD COLUMN IF NOT EXISTS shared_provider TEXT NULL, '
            . 'ADD COLUMN IF NOT EXISTS revision INTEGER NOT NULL DEFAULT 0'
        );
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = 'core_api_badge_shared_pair' "
            . "AND conrelid = 'public.core_api_badge'::regclass) THEN "
            . 'ALTER TABLE public.core_api_badge ADD CONSTRAINT core_api_badge_shared_pair '
            . 'CHECK ((shared_key_id IS NULL) = (shared_provider IS NULL)); '
            . 'END IF; END $$'
        );
        // Core compares the deparsed definition with exactly this projection; an existing view is left as it is.
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF to_regclass('public.chevo_key_references') IS NULL THEN "
            . "EXECUTE 'CREATE VIEW public.chevo_key_references AS SELECT id, label, shared_key_id FROM public.core_api_badge'; "
            . 'END IF; END $$'
        );
        foreach (self::CONNECTOR_TABLES as $table) {
            $this->replaceBadgeForeignKey($table, 'RESTRICT');
        }
    }

    /**
     * Restores SET NULL foreign keys and drops the view and the columns, so every badge is local again.
     *
     * Refuses while any badge is linked to a global key: dropping the link would
     * silently put its retained local value back in use. Switch those badges to
     * local first. The lock keeps a link from being written until the columns go.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "DO \$\$ BEGIN "
            . "IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_api_badge' AND column_name = 'shared_key_id') THEN "
            . 'LOCK TABLE public.core_api_badge IN SHARE ROW EXCLUSIVE MODE; '
            . "IF EXISTS (SELECT 1 FROM public.core_api_badge WHERE shared_key_id IS NOT NULL) THEN "
            . "RAISE EXCEPTION 'API badges are linked to global keys; switch them to local before rolling back'; "
            . 'END IF; END IF; END $$'
        );
        foreach (self::CONNECTOR_TABLES as $table) {
            $this->replaceBadgeForeignKey($table, 'SET NULL');
        }
        $this->addSql('DROP VIEW IF EXISTS public.chevo_key_references');
        $this->addSql('ALTER TABLE public.core_api_badge DROP CONSTRAINT IF EXISTS core_api_badge_shared_pair');
        $this->addSql(
            'ALTER TABLE public.core_api_badge '
            . 'DROP COLUMN IF EXISTS shared_key_id, DROP COLUMN IF EXISTS shared_provider, DROP COLUMN IF EXISTS revision'
        );
    }

    /**
     * Recreates one connector's badge foreign key with the given delete rule, under its existing name.
     */
    private function replaceBadgeForeignKey(string $table, string $onDelete): void
    {
        $constraint = $table . '_api_badge_fk';
        $this->addSql("ALTER TABLE public.{$table} DROP CONSTRAINT IF EXISTS {$constraint}");
        $this->addSql(
            "ALTER TABLE public.{$table} ADD CONSTRAINT {$constraint} FOREIGN KEY (api_badge_id) "
            . "REFERENCES public.core_api_badge (id) ON DELETE {$onDelete}"
        );
    }
}

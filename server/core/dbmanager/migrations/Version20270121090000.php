<?php

/** Refresh reviewed placements and cache name eligibility without changing any NPC profile. */
declare(strict_types=1);

namespace Chim\Migrations;

use Chim\Core\Entities\System\NpcBiographyCatalog;
use Chim\Core\Entities\System\NpcBiographyImport;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270121090000 extends AbstractMigration {
    /** Describe the cache upgrade in server status. */
    public function getDescription(): string {
        return 'Refresh stock biography identities and record how profiles matched';
    }

    /** Existing installs need the same reviewed records that a fresh installation loads. */
    public function up(Schema $schema): void {
        $identities = NpcBiographyCatalog::loadVerified($this->connection);
        $map = NpcBiographyImport::readIdentityMap((string) file_get_contents(NpcBiographyImport::IDENTITY_FILE));
        $this->addSql('ALTER TABLE core_npc_biography_import ADD COLUMN IF NOT EXISTS match_report jsonb');
        // A name-only import must not reserve a future exact placement's ledger slot.
        $this->addSql('ALTER TABLE core_npc_biography_import DROP CONSTRAINT IF EXISTS core_npc_biography_import_npc_name_key');
        $this->addSql("CREATE UNIQUE INDEX IF NOT EXISTS core_npc_biography_import_match_key
            ON core_npc_biography_import (npc_name, (coalesce(match_report->>'outcome', '') = 'imported_by_name'))");
        $this->addSql('CREATE TABLE IF NOT EXISTS core_npc_biography_name (
            npc_name text PRIMARY KEY, race text, reason text, fields jsonb
        )');
        $this->addSql(
            "INSERT INTO core_npc_biography_stock (plugin, refid, base_plugin, base_formid, npc_name, race, fields)
             SELECT m.plugin, m.refid, m.base_plugin, m.base_formid, m.npc_name, m.race,
                    to_jsonb(b) - ARRAY['npc_name', 'gender', 'race', 'refid', 'tts_filter_preset']
             FROM jsonb_to_recordset(CAST(:rows AS jsonb)) AS m(
                 npc_name text, plugin text, refid text, base_plugin text, base_formid text, race text
             ) JOIN pg_temp.npc_biographies b USING (npc_name)
             ON CONFLICT (plugin, refid) DO NOTHING",
            ['rows' => json_encode(array_values($identities), JSON_THROW_ON_ERROR)]
        );
        // Cache rejection reasons too. Only eligible rows without a placement need another field payload.
        $this->addSql(
            "INSERT INTO core_npc_biography_name (npc_name, race, reason, fields)
             SELECT b.npc_name, coalesce(s.race, m.fallback_race),
                    CASE WHEN s.npc_name IS NULL AND m.fallback_race IS NULL THEN m.reason END,
                    CASE WHEN m.fallback_race IS NOT NULL THEN to_jsonb(b) END
             FROM pg_temp.npc_biographies b LEFT JOIN core_npc_biography_stock s USING (npc_name)
             LEFT JOIN jsonb_to_recordset(CAST(:rows AS jsonb)) AS m(
                 npc_name text, reason text, fallback_race text
             ) USING (npc_name)
             ON CONFLICT (npc_name) DO UPDATE SET race = excluded.race, reason = excluded.reason, fields = excluded.fields",
            ['rows' => json_encode($map['unmappedRows'], JSON_THROW_ON_ERROR)]
        );
    }

    /** Preserve the one-time ledger and its audit details across a rollback. */
    public function down(Schema $schema): void {
        $this->addSql('DROP TABLE IF EXISTS core_npc_biography_name');
    }
}

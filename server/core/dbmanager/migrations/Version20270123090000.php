<?php

/** Cache the two reviewed dog placements without changing existing profiles or import history. */
declare(strict_types=1);

namespace Chim\Migrations;

use Chim\Core\Entities\System\NpcBiographyCatalog;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270123090000 extends AbstractMigration {
    /** Identify the cache update in server status. */
    public function getDescription(): string {
        return 'Link the stock biographies for Meeko and Barbas to their placed actors';
    }

    /** Fresh installs already have these placements through the original catalog migration. */
    public function up(Schema $schema): void {
        $map = NpcBiographyCatalog::loadVerified($this->connection);
        foreach (['meeko', 'barbas'] as $name) {
            $this->addSql(
                "INSERT INTO core_npc_biography_stock (plugin, refid, base_plugin, base_formid, npc_name, race, fields)
                 SELECT :plugin, :refid, :base_plugin, :base_formid, b.npc_name, :race,
                        to_jsonb(b) - ARRAY['npc_name', 'gender', 'race', 'refid', 'tts_filter_preset']
                 FROM pg_temp.npc_biographies b WHERE b.npc_name = :npc_name
                 ON CONFLICT (plugin, refid) DO NOTHING",
                $map[$name]
            );
        }
        // Keep Meeko's non-unique base out of name fallback. Barbas can now use the stock fields.
        $this->addSql(
            "UPDATE core_npc_biography_name b SET race = s.race, fields = NULL,
                    reason = CASE WHEN b.npc_name = 'meeko' THEN 'not_unique_flag' END
             FROM core_npc_biography_stock s WHERE b.npc_name = s.npc_name AND b.npc_name IN ('meeko', 'barbas')"
        );
    }

    /** Restore the original name fallback rules without undoing imports. */
    public function down(Schema $schema): void {
        $this->addSql(
            "UPDATE core_npc_biography_name b SET race = NULL, reason = 'not_unique_flag' WHERE b.npc_name = 'meeko'"
        );
        $this->addSql(
            "UPDATE core_npc_biography_name b SET fields = s.fields FROM core_npc_biography_stock s
             WHERE b.npc_name = s.npc_name AND b.npc_name = 'barbas'"
        );
        $this->addSql("DELETE FROM core_npc_biography_stock WHERE npc_name IN ('meeko', 'barbas')");
    }
}

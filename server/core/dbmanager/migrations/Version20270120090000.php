<?php

/** Cache reviewed biographies so NPC registration never reads a catalog file. */
declare(strict_types=1);

namespace Chim\Migrations;

use Chim\Core\Entities\System\NpcBiographyCatalog;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270120090000 extends AbstractMigration {
    /** Describes the stock catalog in server status. */
    public function getDescription(): string {
        return 'Cache stock biographies by reviewed actor and base identity';
    }

    /** Load the reviewed map once so registration needs only one indexed database lookup. */
    public function up(Schema $schema): void {
        $map = NpcBiographyCatalog::loadVerified($this->connection);
        // Cache only the mapped stock fields. Keep profile writes and their ledger in the importer.
        $this->addSql('CREATE TABLE IF NOT EXISTS core_npc_biography_stock (
            plugin text NOT NULL, refid text NOT NULL, base_plugin text NOT NULL, base_formid text NOT NULL,
            npc_name text NOT NULL UNIQUE, race text NOT NULL, fields jsonb NOT NULL, PRIMARY KEY (plugin, refid)
        )');
        $this->addSql(
            "INSERT INTO core_npc_biography_stock (plugin, refid, base_plugin, base_formid, npc_name, race, fields)
             SELECT m.plugin, m.refid, m.base_plugin, m.base_formid, m.npc_name, m.race,
                    to_jsonb(b) - ARRAY['npc_name', 'gender', 'race', 'refid', 'tts_filter_preset']
             FROM jsonb_to_recordset(CAST(:identities AS jsonb)) AS m(
                 npc_name text, plugin text, refid text, base_plugin text, base_formid text, race text
             ) JOIN pg_temp.npc_biographies b USING (npc_name)
             ON CONFLICT (plugin, refid) DO NOTHING",
            ['identities' => json_encode(array_values($map), JSON_THROW_ON_ERROR)]
        );
    }

    /** Keep applied profiles and the one-time import ledger. */
    public function down(Schema $schema): void {
        $this->addSql('DROP TABLE IF EXISTS core_npc_biography_stock');
    }
}

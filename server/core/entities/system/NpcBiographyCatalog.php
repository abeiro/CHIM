<?php

/** Exposes immutable bundled biographies with their reviewed stable identity bindings. */
declare(strict_types=1);

namespace Chim\Core\Entities\System;

use Chim\Core\DbManager\Dao\NpcBiographyImportDAO;
use Chim\Core\DbManager\Dao\NpcBiographyTemplateDAO;
use Chim\Core\DbManager\Editor\EditError;
use Doctrine\DBAL\Connection;
use InvalidArgumentException;
use RuntimeException;

final class NpcBiographyCatalog
{
    /** Loads the existing trusted session-local catalog only on an explicit catalog request. */
    public static function read(array $query): array
    {
        $name = $query['name'] ?? null;
        if (array_key_exists('name', $query)) {
            NpcBiographyTemplate::keys($query, ['name']);
            if (!is_string($name) || $name === '' || !mb_check_encoding($name, 'UTF-8') || str_contains($name, "\0") || mb_strlen($name) > 128) {
                throw new InvalidArgumentException('Catalog name must be UTF-8 text of at most 128 characters.');
            }
            $options = [];
        } else {
            $options = NpcBiographyTemplate::pageOptions($query, false);
        }
        $mapped = self::loadVerified();
        $result = NpcBiographyImportDAO::browseCatalog($name, $options);
        if ($name !== null && $result['item'] === null) {
            throw EditError::notFound('Bundled biography not found.');
        }
        // Labels only look up rows of the fixed reviewed map; they never search or identify live NPCs.
        foreach ($name === null ? $result['items'] : [$result['item']] as $index => $row) {
            $identity = $mapped[$row['npc_name']] ?? null;
            $row['target'] = $identity === null ? null : ['kind' => 'actor', 'plugin' => $identity['plugin'],
                'formid' => $identity['refid'], 'base_plugin' => $identity['base_plugin'], 'base_formid' => $identity['base_formid']];
            $row['binding_status'] = $identity === null ? 'unmatched_in_reviewed_map' : 'reviewed_actor_and_base';
            if ($name === null) {
                $result['items'][$index] = $row;
            } else {
                $result['item'] = $row;
            }
        }
        return ['source' => 'bundled', 'writable' => false, 'catalog_digest' => NpcBiographyImport::CATALOG_DIGEST] + $result;
    }

    /**
     * Pages every biography the library page lists: the stock (bundled) catalog and the saved, undeleted templates,
     * by name, each with its source (stock, custom from an upload, or manual typed in the editor). ?source= keeps one.
     * A stock entry carries the catalog's list columns and reviewed binding; a template carries its saved document.
     *
     * @return array{items: list<array<string, mixed>>, total: int, limit: int, offset: int, source: string}
     */
    public static function library(array $query): array
    {
        $source = $query['source'] ?? '';
        if (!is_string($source) || !in_array($source, ['', 'stock', 'custom', 'manual'], true)) {
            throw new InvalidArgumentException('source must be empty, stock, custom or manual.');
        }
        unset($query['source']);
        $options = NpcBiographyTemplate::pageOptions($query, false);
        $mapped = self::loadVerified();
        $page = NpcBiographyImportDAO::browseLibrary($options, $source);
        $stockNames = [];
        foreach ($page['items'] as $entry) {
            if ($entry['source'] === 'stock') {
                $stockNames[] = $entry['name'];
            }
        }
        $stock = NpcBiographyImportDAO::libraryRows($stockNames);
        $items = [];
        foreach ($page['items'] as $entry) {
            if ($entry['source'] !== 'stock') {
                $items[] = NpcBiographyTemplateDAO::read((string) $entry['id']);
                continue;
            }
            $row = $stock[$entry['name']] ?? ['npc_name' => $entry['name'], 'preview' => '', 'oghma_knowledge_tags' => null, 'profile_field_count' => 0];
            $identity = $mapped[$row['npc_name']] ?? null;
            $row['target'] = $identity === null ? null : ['kind' => 'actor', 'plugin' => $identity['plugin'],
                'formid' => $identity['refid'], 'base_plugin' => $identity['base_plugin'], 'base_formid' => $identity['base_formid']];
            $row['binding_status'] = $identity === null ? 'unmatched_in_reviewed_map' : 'reviewed_actor_and_base';
            $items[] = ['source' => 'stock'] + $row;
        }

        return ['items' => $items, 'total' => $page['total'], 'limit' => $options['limit'], 'offset' => $options['offset'], 'source' => $source];
    }

    /**
     * Loads the session-local stock catalog after checking it against the reviewed digest; returns the reviewed identities by NPC name.
     *
     * @return array<string, array<string, mixed>>
     */
    public static function loadVerified(?Connection $connection = null): array
    {
        return array_column(self::loadVerifiedMap($connection)['identities'], null, 'npc_name');
    }

    /** Validate both inputs before using either the placed actors or the unmatched names. */
    private static function loadVerifiedMap(?Connection $connection): array
    {
        if (!is_readable(NpcBiographyImport::CATALOG_FILE) || !is_readable(NpcBiographyImport::IDENTITY_FILE)) {
            throw new RuntimeException('Bundled biography data is unavailable.');
        }
        $sql = file_get_contents(NpcBiographyImport::CATALOG_FILE);
        $identityJson = file_get_contents(NpcBiographyImport::IDENTITY_FILE);
        if ($sql === false || $identityJson === false) {
            throw new RuntimeException('Bundled biography data is unavailable.');
        }
        $identities = NpcBiographyImport::readIdentityMap($identityJson);
        $loaded = NpcBiographyImportDAO::loadCatalog($sql, $connection);
        if ($loaded['row_count'] !== NpcBiographyImport::CATALOG_ROWS || $loaded['digest'] !== NpcBiographyImport::CATALOG_DIGEST) {
            throw new RuntimeException('Bundled biography catalog does not match the reviewed digest.');
        }

        return $identities;
    }

    /** Refresh only the two factory caches. Keep registered NPCs and the import ledger untouched. */
    public static function sync(Connection $connection): void
    {
        if (!$connection->isTransactionActive()) {
            throw new RuntimeException('Refreshing stock biographies requires the migration transaction.');
        }
        $map = self::loadVerifiedMap($connection);
        $identities = json_encode($map['identities'], JSON_THROW_ON_ERROR);
        // Remove moved and renamed placements first. Both the placement and the name are unique.
        $connection->executeStatement(
            'DELETE FROM core_npc_biography_stock s WHERE NOT EXISTS (
                SELECT FROM jsonb_to_recordset(CAST(:rows AS jsonb)) AS m(plugin text, refid text, npc_name text)
                WHERE (m.plugin, m.refid, m.npc_name) = (s.plugin, s.refid, s.npc_name)
            )',
            ['rows' => $identities]
        );
        $connection->executeStatement(
            'DELETE FROM core_npc_biography_name n WHERE NOT EXISTS (
                SELECT FROM pg_temp.npc_biographies b WHERE b.npc_name = n.npc_name
            )'
        );
        $connection->executeStatement(
            "INSERT INTO core_npc_biography_stock (plugin, refid, base_plugin, base_formid, npc_name, race, fields)
             SELECT m.plugin, m.refid, m.base_plugin, m.base_formid, m.npc_name, m.race,
                    to_jsonb(b) - ARRAY['npc_name', 'gender', 'race', 'refid', 'tts_filter_preset']
             FROM jsonb_to_recordset(CAST(:rows AS jsonb)) AS m(
                 npc_name text, plugin text, refid text, base_plugin text, base_formid text, race text
             ) JOIN pg_temp.npc_biographies b USING (npc_name)
             ON CONFLICT (plugin, refid) DO UPDATE SET base_plugin = excluded.base_plugin, base_formid = excluded.base_formid,
                npc_name = excluded.npc_name, race = excluded.race, fields = excluded.fields
             WHERE core_npc_biography_stock IS DISTINCT FROM excluded",
            ['rows' => $identities]
        );
        // Meeko has a reviewed placement but no unique flag. Never match him by name alone.
        // Cache rejection reasons too. Only eligible rows without a placement need another field payload.
        $connection->executeStatement(
            "INSERT INTO core_npc_biography_name (npc_name, race, reason, fields)
             SELECT b.npc_name, coalesce(s.race, m.fallback_race),
                    CASE WHEN b.npc_name = 'meeko' THEN 'not_unique_flag'
                         WHEN s.npc_name IS NULL AND m.fallback_race IS NULL THEN m.reason END,
                    CASE WHEN m.fallback_race IS NOT NULL THEN to_jsonb(b) END
             FROM pg_temp.npc_biographies b LEFT JOIN core_npc_biography_stock s USING (npc_name)
             LEFT JOIN jsonb_to_recordset(CAST(:rows AS jsonb)) AS m(
                 npc_name text, reason text, fallback_race text
             ) USING (npc_name)
             ON CONFLICT (npc_name) DO UPDATE SET race = excluded.race, reason = excluded.reason, fields = excluded.fields
             WHERE core_npc_biography_name IS DISTINCT FROM excluded",
            ['rows' => json_encode($map['unmappedRows'], JSON_THROW_ON_ERROR)]
        );
    }
}

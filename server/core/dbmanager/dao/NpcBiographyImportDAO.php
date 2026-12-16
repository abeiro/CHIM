<?php

/**
 * Loads the factory biography catalog into the session and fills registered NPCs from it, recording each import.
 *
 * Registration uses the same field and identity checks as the one-time command-line import.
 */
declare(strict_types=1);

namespace Chim\Core\DbManager\Dao;

use Chim\Core\Entities\System\NpcBiographyImport;
use Chim\Core\Entities\System\NpcBiographyTemplate;
use Chim\Core\Entities\System\NpcProfileValues;
use Chim\Lib\Logger;
use DateTimeImmutable;
use Doctrine\DBAL\ArrayParameterType;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\Types\Types;
use Doctrine\ORM\EntityManagerInterface;
use LogicException;
use RuntimeException;
use Throwable;

class NpcBiographyImportDAO
{
    // core_npc column => how its value is taken from the catalog row (see sourceValue()).
    public const FIELDS = [
        'core' => 'core',
        'npc_static_bio' => 'npc_static_bio+skills',
        'personality' => 'personality',
        'speechstyle' => 'speechstyle',
        'appearance' => 'appearance',
        'occupation' => 'occupation',
        'relationships' => 'relationships',
        'goals' => 'goals',
        'voiceid' => 'voiceid',
        'oghma_knowledge_tags' => 'oghma_knowledge_tags',
    ];

    public const CATALOG_COLUMNS = ['core', 'npc_static_bio', 'skills', 'personality', 'speechstyle', 'appearance', 'occupation', 'goals', 'voiceid', 'oghma_knowledge_tags'];

    // The digest query of data/npc_biographies.md, over every column in the documented order.
    private const DIGEST_SQL = 'SELECT count(*) AS row_count, encode(sha256(convert_to(string_agg(json_build_array('
        . 'npc_name, oghma_knowledge_tags, core, npc_static_bio, appearance, personality, relationships, occupation, '
        . "skills, speechstyle, goals, voiceid, gender, race, refid, tts_filter_preset)::text || E'\\n', '' "
        . "ORDER BY npc_name COLLATE \"C\"), 'UTF8')), 'hex') AS digest FROM pg_temp.npc_biographies";

    private static ?self $instance = null;

    private function __construct(private readonly EntityManagerInterface $entityManager)
    {
    }

    public static function configure(EntityManagerInterface $entityManager): void
    {
        self::$instance = new self($entityManager);
    }

    /**
     * Runs the catalog SQL file in this session and returns the row count and digest of what it loaded.
     *
     * The standalone loader owns its transaction. During migration the supplied
     * connection already owns one, so only run the bundled file's inner SQL.
     *
     * @return array{row_count: int, digest: string}
     */
    public static function loadCatalog(string $sql, ?Connection $connection = null): array
    {
        $migration = $connection !== null;
        $connection ??= self::connection();
        if ($migration) {
            // Never commit or roll back the migration runner's transaction.
            $start = strpos($sql, "\nBEGIN;");
            $sql = rtrim($sql);
            if (!$connection->isTransactionActive() || $start === false || !str_ends_with($sql, "\nCOMMIT;")) {
                throw new LogicException('Expected a wrapped biography catalog inside a migration.');
            }
            $sql = substr($sql, $start + strlen("\nBEGIN;"), -strlen("\nCOMMIT;"));
        } elseif ($connection->isTransactionActive()) {
            throw new LogicException('The biography catalog must be loaded outside a transaction.');
        }
        try {
            $connection->executeStatement($sql);
        } catch (Throwable $exception) {
            if ($migration) {
                throw $exception;
            }
            try {
                $connection->executeStatement('ROLLBACK');
            } catch (Throwable) {
                // No transaction was left open.
            }
            throw new RuntimeException('Loading the biography catalog failed: ' . $exception->getMessage(), 0, $exception);
        }
        $row = $connection->fetchAssociative(self::DIGEST_SQL);

        return ['row_count' => (int) $row['row_count'], 'digest' => (string) $row['digest']];
    }

    /**
     * Reads only this session's verified temporary catalog, never a donor or permanent table.
     *
     * A named lookup still returns that stored row unchanged. A page uses the same
     * name order for asc and the reverse of that name for desc, then the same
     * limit and offset, and adds knowledge tags plus how many extended profile
     * texts contain something other than spaces, tabs or line breaks.
     */
    public static function browseCatalog(?string $name, array $options): array
    {
        $connection = self::connection();
        if ($name !== null) {
            $row = $connection->fetchAssociative('SELECT * FROM pg_temp.npc_biographies WHERE npc_name = ?', [$name]);
            return ['item' => $row === false ? null : $row];
        }
        $where = "lower(npc_name) LIKE :q ESCAPE '!' AND lower(npc_name) LIKE :prefix";
        $parameters = ['q' => '%' . str_replace(['!', '%', '_'], ['!!', '!%', '!_'], $options['q']) . '%',
            'prefix' => $options['prefix'] . '%'];
        $total = (int) $connection->fetchOne('SELECT count(*) FROM pg_temp.npc_biographies WHERE ' . $where, $parameters);
        // DESC reverses npc_name only. That name is the row identity, so there is no second sort key.
        // Match the profile's text trim and treat an empty relationship object as missing.
        $space = "U&' \\0009\\000A\\000B\\000C\\000D\\00A0\\1680\\2000\\2001\\2002\\2003\\2004\\2005"
            . "\\2006\\2007\\2008\\2009\\200A\\2028\\2029\\202F\\205F\\3000\\FEFF'";
        $filled = [];
        foreach (['npc_static_bio', 'personality', 'appearance', 'relationships', 'occupation', 'skills', 'speechstyle', 'goals'] as $column) {
            $present = $column === 'relationships'
                ? "translate({$column}, {$space}, '') NOT IN ('', '{}')"
                : "btrim({$column}, {$space}) <> ''";
            $filled[] = "(CASE WHEN {$present} THEN 1 ELSE 0 END)";
        }
        $items = $connection->fetchAllAssociative(
            "SELECT npc_name, left(coalesce(core, ''), 400) AS preview, oghma_knowledge_tags, "
            . '(' . implode(' + ', $filled) . ')::integer AS profile_field_count '
            . 'FROM pg_temp.npc_biographies WHERE ' . $where
            . (($options['order'] ?? 'asc') === 'desc' ? ' ORDER BY npc_name COLLATE "C" DESC' : ' ORDER BY npc_name COLLATE "C"')
            . ' LIMIT ' . $options['limit'] . ' OFFSET ' . $options['offset'],
            $parameters
        );
        foreach ($items as $index => $item) {
            $items[$index]['profile_field_count'] = (int) $item['profile_field_count'];
        }

        return ['items' => $items, 'total' => $total, 'limit' => $options['limit'], 'offset' => $options['offset']];
    }

    /**
     * Pages this session's verified temporary catalog (stock) and the saved, undeleted templates together, by name.
     *
     * Each entry is ['source' => stock|custom|manual, 'name', 'id' (a template's ID, null for stock)]; $source ('' for
     * all) keeps one source. A template is custom when it was stored from an uploaded file, manual when typed. The
     * caller reads each entry's details. Ties of equal names go stock first, then by template ID.
     *
     * @param array{q: string, prefix: string, order: string, limit: int, offset: int} $options
     * @return array{items: list<array{source: string, name: string, id: ?string}>, total: int}
     */
    public static function browseLibrary(array $options, string $source): array
    {
        $connection = self::connection();
        $library = "SELECT 'stock' AS source, npc_name AS name, NULL::text AS id FROM pg_temp.npc_biographies "
            . "UNION ALL SELECT CASE WHEN origin = 'import' THEN 'custom' ELSE 'manual' END, name, id::text "
            . 'FROM core_npc_biography_template WHERE deleted = 0';
        $where = "lower(l.name) LIKE :q ESCAPE '!' AND lower(l.name) LIKE :prefix";
        $parameters = ['q' => '%' . str_replace(['!', '%', '_'], ['!!', '!%', '!_'], $options['q']) . '%',
            'prefix' => $options['prefix'] . '%'];
        if ($source !== '') {
            $where .= ' AND l.source = :source';
            $parameters['source'] = $source;
        }
        $total = (int) $connection->fetchOne('SELECT count(*) FROM (' . $library . ') l WHERE ' . $where, $parameters);
        $direction = ($options['order'] ?? 'asc') === 'desc' ? ' DESC' : '';
        $items = $connection->fetchAllAssociative(
            'SELECT l.source, l.name, l.id FROM (' . $library . ') l WHERE ' . $where
            . ' ORDER BY lower(l.name) COLLATE "C"' . $direction . ", CASE WHEN l.source = 'stock' THEN 0 ELSE 1 END, l.id"
            . ' LIMIT ' . $options['limit'] . ' OFFSET ' . $options['offset'],
            $parameters
        );

        return ['items' => array_map(static fn (array $row): array => ['source' => (string) $row['source'], 'name' => (string) $row['name'],
            'id' => $row['id'] === null ? null : (string) $row['id']], $items), 'total' => $total];
    }

    /**
     * Returns the list columns of the named stock biographies (as browseCatalog() pages them), by name.
     *
     * @param list<string> $names
     * @return array<string, array{npc_name: string, preview: string, oghma_knowledge_tags: ?string, profile_field_count: int}>
     */
    public static function libraryRows(array $names): array
    {
        if ($names === []) {
            return [];
        }
        $space = "U&' \\0009\\000A\\000B\\000C\\000D\\00A0\\1680\\2000\\2001\\2002\\2003\\2004\\2005"
            . "\\2006\\2007\\2008\\2009\\200A\\2028\\2029\\202F\\205F\\3000\\FEFF'";
        $filled = [];
        foreach (['npc_static_bio', 'personality', 'appearance', 'relationships', 'occupation', 'skills', 'speechstyle', 'goals'] as $column) {
            $present = $column === 'relationships'
                ? "translate({$column}, {$space}, '') NOT IN ('', '{}')"
                : "btrim({$column}, {$space}) <> ''";
            $filled[] = "(CASE WHEN {$present} THEN 1 ELSE 0 END)";
        }
        $rows = self::connection()->fetchAllAssociative(
            "SELECT npc_name, left(coalesce(core, ''), 400) AS preview, oghma_knowledge_tags, "
            . '(' . implode(' + ', $filled) . ')::integer AS profile_field_count FROM pg_temp.npc_biographies WHERE npc_name IN (:names)',
            ['names' => $names],
            ['names' => ArrayParameterType::STRING]
        );
        $byName = [];
        foreach ($rows as $row) {
            $row['profile_field_count'] = (int) $row['profile_field_count'];
            $byName[(string) $row['npc_name']] = $row;
        }

        return $byName;
    }

    // Catalog keys retain apostrophes and hyphens. Fold typographic variants before the indexed lookup.
    private const NAME_MATCH_SQL = <<<'SQL'
        SELECT n.canonical_name, a.character_id, a.plugin, a.refid, a.base_plugin, a.base_formid, a.race,
               a.template_plugin, a.template_formid, b.npc_name, b.race AS expected_race, b.reason,
               EXISTS (SELECT 1 FROM core_npc_biography_stock s
                       WHERE (s.plugin, s.refid) = (a.plugin, a.refid)
                          OR (s.base_plugin, s.base_formid) = (a.base_plugin, a.base_formid)
                             AND s.npc_name <> b.npc_name) AS known_identity,
               (EXISTS (SELECT 1 FROM core_npc_biography_stock s JOIN core_npc_actor x
                        USING (plugin, refid, base_plugin, base_formid) WHERE s.npc_name = b.npc_name)
                OR EXISTS (SELECT 1 FROM core_npc_actor x JOIN core_npc_biography_stock s
                           USING (plugin, refid, base_plugin, base_formid) WHERE x.character_id = a.character_id)) AS exact_registered
        FROM core_npc_actor a JOIN core_npc n USING (character_id)
        JOIN core_npc_biography_name b ON b.npc_name = regexp_replace(
            translate(lower(trim(n.canonical_name)), '’‘‐‑–—', '''''----'), '[[:space:]]+', '_', 'g')
        WHERE a.plugin <> ''
        SQL;

    /** Only a stable actor and an unambiguous catalog key can substitute for a reviewed placement. */
    private static function nameRejection(array $actor): ?string {
        if (!$actor['plugin'] || !$actor['base_plugin'] || !$actor['base_formid']
            || str_starts_with($actor['refid'], 'FF') || str_starts_with($actor['base_formid'], 'FF')
            || $actor['template_plugin'] !== null || $actor['template_formid'] !== null) {
            return 'runtime_or_template';
        }
        if ($actor['known_identity'] || $actor['exact_registered']) {
            return 'identity_conflict';
        }
        if ($actor['reason'] !== null || preg_match('/(?:^|_)(guard|bandit|soldier|watchman)$/', $actor['npc_name'])) {
            return $actor['reason'] ?? 'generic_name';
        }
        // A missing race cannot establish a family for a name-only match.
        $stored = self::raceFamily((string) $actor['race']);
        return $stored !== '' && $stored === self::raceFamily((string) $actor['expected_race'])
            ? null : 'race_family_mismatch';
    }

    /** Compare editor IDs without child or vampire variants, keeping the beast races separate. */
    private static function raceFamily(string $race): string {
        $race = preg_replace('/race(child)?(vampire)?$/', '', strtolower(trim($race)));
        return match ($race) {
            'nord', 'imperial', 'redguard', 'breton', 'elder' => 'human',
            'darkelf', 'highelf', 'woodelf', 'snowelf' => 'elf',
            default => $race,
        };
    }

    /** Apply a cached stock row inside the transaction that just created this NPC and its only actor. */
    public static function applyStock(Connection $connection, int $characterId, string $plugin, string $refId): void {
        $entry = $connection->fetchAssociative(
            'SELECT b.*, a.character_id, a.race AS actor_race FROM core_npc_biography_stock b '
            . 'JOIN core_npc_actor a USING (plugin, refid, base_plugin, base_formid) '
            . 'WHERE b.plugin = ? AND b.refid = ? AND a.character_id = ?',
            [$plugin, $refId, $characterId]
        );
        if ($entry === false) {
            $actor = $connection->fetchAssociative(self::NAME_MATCH_SQL . ' AND a.character_id = ? AND a.plugin = ? AND a.refid = ?',
                [$characterId, $plugin, $refId]);
            if ($actor === false) {
                return;
            }
            $reason = self::nameRejection($actor);
            if ($reason !== null) {
                Logger::log(Logger::INFO, 'NpcRegistration', [
                    'character_id' => $characterId, 'npc_name' => $actor['npc_name'], 'stock_biography_skipped' => $reason,
                ]);
                return;
            }
            $entry = ['race' => $actor['expected_race'], 'by_name' => true] + $actor;
            $entry['fields'] = $connection->fetchOne(
                'SELECT coalesce(s.fields, b.fields) FROM core_npc_biography_name b
                 LEFT JOIN core_npc_biography_stock s USING (npc_name) WHERE b.npc_name = ?', [$entry['npc_name']]
            );
        } else {
            // Keep the observed race distinct from the reviewed one.
            $actor = ['race' => $entry['actor_race']] + $entry;
        }
        $fields = json_decode($entry['fields'], true, 32, JSON_THROW_ON_ERROR);
        self::importOne($connection, $entry, $actor, $fields, 1, true, true,
            NpcBiographyImport::CATALOG_DIGEST, new DateTimeImmutable(), false);
    }

    /**
     * Plans or applies the catalog and its eligible name matches in one transaction.
     *
     * $map lists the reviewed identities (npc_name, plugin, refid,
     * base_plugin, base_formid). $selected limits the rows reported and
     * written; every mapped row still counts when finding an NPC that two
     * rows map to. Nothing is written unless $apply and $fillNull are both
     * true. Any unexpected error rolls the whole run back. $sourceRows,
     * when given, are the rows to import (npc_name => catalog columns, as
     * NpcBiographyImport::readCsv() returns them) in place of the session's
     * pg_temp.npc_biographies, and $catalogDigest is the digest of their file.
     *
     * @param list<array{npc_name: string, plugin: string, refid: string, base_plugin: string, base_formid: string}> $map
     * @param array<string, true>|null $selected npc_name => true, or null for every row.
     * @param list<array<string, mixed>> $unmappedRows Catalog keys without a reviewed placement.
     * @param array<string, array<string, string|null>>|null $sourceRows
     * @return list<array<string, mixed>>
     */
    public static function run(
        array $map,
        ?array $selected,
        bool $apply,
        bool $fillNull,
        string $catalogDigest,
        DateTimeImmutable $now,
        ?array $sourceRows = null,
        array $unmappedRows = []
    ): array {
        $connection = self::connection();

        return $connection->transactional(static function () use ($connection, $map, $selected, $apply, $fillNull, $catalogDigest, $now, $sourceRows, $unmappedRows): array {
            // Every key is locked in one order, before its actor row, as the other actor writers do.
            usort($map, static fn (array $a, array $b): int => [$a['plugin'], $a['refid']] <=> [$b['plugin'], $b['refid']]);
            $actors = [];
            foreach ($map as $entry) {
                NpcActorDAO::lockActorKey($connection, $entry['plugin'], $entry['refid']);
                $actor = $connection->fetchAssociative(
                    'SELECT character_id, race, base_plugin, base_formid FROM core_npc_actor WHERE plugin = :plugin AND refid = :refId FOR SHARE',
                    ['plugin' => $entry['plugin'], 'refId' => $entry['refid']]
                );
                if ($actor !== false) {
                    $actors[$entry['npc_name']] = $actor;
                }
            }
            if ($sourceRows === null) {
                // Resolve all exact placements before considering names, even with --only.
                $map = array_column([...$map, ...$unmappedRows], null, 'npc_name');
                $candidates = $connection->fetchAllAssociative(
                    self::NAME_MATCH_SQL . ' ORDER BY a.plugin, a.refid FOR SHARE OF a'
                );
                foreach ($candidates as $candidate) {
                    $name = $candidate['npc_name'];
                    if (!isset($map[$name]) || (isset($actors[$name]) && !isset($map[$name]['by_name']))) {
                        continue;
                    }
                    $reason = self::nameRejection($candidate);
                    if (isset($actors[$name])) {
                        if ($reason === null) {
                            $map[$name]['rejection'] = 'ambiguous_name';
                        }
                        continue;
                    }
                    $map[$name] = ['by_name' => true, 'race' => $candidate['expected_race'], 'rejection' => $reason] + $candidate;
                    if ($reason === null) {
                        $actors[$name] = $candidate;
                    }
                }
            }
            $rowsPerCharacter = [];
            foreach ($actors as $actor) {
                $rowsPerCharacter[(int) $actor['character_id']] = ($rowsPerCharacter[(int) $actor['character_id']] ?? 0) + 1;
            }

            $catalog = $sourceRows ?? self::catalogRows($connection, array_keys($actors));
            $results = [];
            foreach ($map as $entry) {
                $name = $entry['npc_name'];
                if ($selected !== null && !isset($selected[$name])) {
                    continue;
                }
                $result = ['npc_name' => $name, 'plugin' => $entry['plugin'] ?? null, 'refid' => $entry['refid'] ?? null];
                if (isset($entry['rejection'])) {
                    $results[] = $result + ['outcome' => 'rejected', 'reason' => $entry['rejection']];
                    continue;
                }
                $actor = $actors[$name] ?? null;
                if ($actor === null) {
                    $results[] = $result + ['outcome' => 'not_registered'];
                    continue;
                }
                $characterId = (int) $actor['character_id'];
                $result['character_id'] = $characterId;
                // The stock backfill respects an explicit application or a currently enabled template.
                if ($sourceRows === null && $connection->fetchOne(
                    'SELECT 1 FROM core_npc_biography_application WHERE character_id = ?
                     UNION ALL SELECT 1 FROM core_npc_biography_template WHERE enabled = 1 AND deleted = 0 AND target_key IN (?, ?)',
                    [$characterId,
                        NpcBiographyTemplate::targetKey(['kind' => 'actor', 'plugin' => $entry['plugin'], 'formid' => $entry['refid']]),
                        NpcBiographyTemplate::targetKey(['kind' => 'base', 'plugin' => $entry['base_plugin'], 'formid' => $entry['base_formid']])]
                )) {
                    $results[] = $result + ['outcome' => 'rejected', 'reason' => 'template_precedence'];
                    continue;
                }
                $results[] = $result + self::importOne(
                    $connection, $entry, $actor, $catalog[$name] ?? null, $rowsPerCharacter[$characterId], $apply, $fillNull, $catalogDigest, $now, $sourceRows !== null
                );
            }

            return $results;
        });
    }

    /**
     * Decides, and when allowed writes, the import of one registered row; returns its outcome and field report.
     *
     * @param array{npc_name: string, plugin: string, refid: string, base_plugin: string, base_formid: string} $entry
     * @param array<string, mixed> $actor
     * @param array<string, string|null>|null $catalogRow
     * @return array<string, mixed>
     */
    private static function importOne(
        Connection $connection,
        array $entry,
        array $actor,
        ?array $catalogRow,
        int $rowsForCharacter,
        bool $apply,
        bool $fillNull,
        string $catalogDigest,
        DateTimeImmutable $now,
        bool $fromCsv
    ): array {
        $characterId = (int) $actor['character_id'];
        if ($catalogRow === null) {
            return ['outcome' => 'rejected', 'reason' => 'catalog_row_missing'];
        }
        // Name candidates carry their actual placement. Reviewed entries must also match the registered base.
        if ($actor['base_plugin'] === null || $actor['base_formid'] === null) {
            return ['outcome' => 'rejected', 'reason' => 'base_unknown'];
        }
        if ($actor['base_plugin'] !== $entry['base_plugin'] || $actor['base_formid'] !== $entry['base_formid']) {
            return ['outcome' => 'rejected', 'reason' => 'base_mismatch', 'stored_base' => "{$actor['base_plugin']}:{$actor['base_formid']}"];
        }
        $byName = isset($entry['by_name']);
        $match = ['outcome' => $byName ? 'imported_by_name' : 'imported'];
        if (!$fromCsv && trim((string) $actor['race']) !== '' && strcasecmp(trim($actor['race']), $entry['race']) !== 0) {
            $match['outcome'] = $byName ? 'imported_by_name' : 'imported_with_race_override';
            $match['stored_race'] = $actor['race'];
            $match['catalog_race'] = $entry['race'];
        }
        if ($rowsForCharacter > 1) {
            return ['outcome' => 'rejected', 'reason' => 'character_mapped_twice'];
        }

        $columns = implode(', ', array_keys(self::FIELDS));
        $npc = $connection->fetchAssociative(
            "SELECT canonical_name, lock_profile, skills, {$columns} FROM core_npc WHERE character_id = :characterId FOR UPDATE",
            ['characterId' => $characterId]
        );
        if ($npc === false) {
            return ['outcome' => 'rejected', 'reason' => 'missing_character'];
        }
        if ($byName && $npc['canonical_name'] !== $actor['canonical_name']) {
            return ['outcome' => 'rejected', 'reason' => 'name_changed'];
        }
        // Concurrent registrations can now compete for the same name on distinct actor keys.
        $connection->fetchOne('SELECT npc_name FROM core_npc_biography_name WHERE npc_name = ? FOR UPDATE', [$entry['npc_name']]);
        $ledger = $connection->fetchAssociative(
            "SELECT character_id, npc_name FROM core_npc_biography_import
             WHERE character_id = :characterId OR (npc_name = :name
                AND (:byName = 1 OR match_report->>'outcome' IS DISTINCT FROM 'imported_by_name'))
             ORDER BY (character_id = :characterId) DESC LIMIT 1 FOR UPDATE",
            ['characterId' => $characterId, 'name' => $entry['npc_name'], 'byName' => (int) $byName]
        );
        if ($ledger !== false) {
            $same = (int) $ledger['character_id'] === $characterId && $ledger['npc_name'] === $entry['npc_name'];

            return $same
                ? ['outcome' => 'already_imported']
                : ['outcome' => 'rejected', 'reason' => 'ledger_conflict'];
        }
        if ((int) $npc['lock_profile'] !== 0) {
            return ['outcome' => 'rejected', 'reason' => 'profile_locked'];
        }

        // NPC prompts already append stored legacy skills after the background.
        if (trim((string) $npc['skills']) !== '') {
            $catalogRow['skills'] = null;
        }
        $fields = [];
        $fill = [];
        $kept = [];
        foreach (self::FIELDS as $column => $source) {
            if ($column === 'relationships' && $fromCsv) {
                continue;
            }
            $value = self::sourceValue($catalogRow, $source);
            if ($npc[$column] !== null) {
                // Any stored value is kept, an empty one included.
                $fields[$column] = 'kept';
                $kept[] = $column;
            } elseif ($value === null) {
                $fields[$column] = 'no_catalog_value';
            } elseif ($column === 'goals' && ($value = NpcProfileValues::parseCatalogGoals($value)) === null) {
                // Catalog goals that are not a plain bullet list are reported and never filled.
                $fields[$column] = 'unusual_catalog_value';
            } else {
                $fields[$column] = $fillNull ? 'fill' : 'null_needs_opt_in';
                $fill[$column] = $value;
            }
        }
        $report = $match + ['fields' => $fields];
        // A CSV row that fills nothing is not recorded, so it never uses up the one import.
        if (!$fillNull || ($fill === [] && $fromCsv)) {
            return ['outcome' => $fill === [] ? 'nothing_to_fill' : 'needs_fill_null'] + $report;
        }
        if (!$apply) {
            return ['outcome' => 'would_import', 'match' => $match['outcome']] + $report;
        }

        // The row is still locked. Write the selected NULL columns together, including structured goals.
        if ($fill !== []) {
            $types = isset($fill['goals']) ? ['goals' => Types::JSON] : [];
            if ($connection->update('core_npc', $fill, ['character_id' => $characterId], $types) !== 1) {
                throw new LogicException("NPC {$characterId} changed while it was locked.");
            }
        }
        $connection->insert('core_npc_biography_import', [
            'character_id' => $characterId,
            'npc_name' => $entry['npc_name'],
            'plugin' => $entry['plugin'],
            'refid' => $entry['refid'],
            'base_plugin' => $entry['base_plugin'],
            'base_formid' => $entry['base_formid'],
            'catalog_digest' => $catalogDigest,
            'match_report' => $match,
            'filled' => array_keys($fill),
            'kept' => $kept,
            'imported_at' => $now,
        ], ['match_report' => Types::JSON, 'filled' => Types::JSON, 'kept' => Types::JSON, 'imported_at' => Types::DATETIME_IMMUTABLE]);

        return $report;
    }

    /**
     * Returns the value a catalog row gives a column; blank text gives none.
     *
     * @param array<string, string|null> $row
     */
    private static function sourceValue(array $row, string $source): ?string
    {
        $value = $source === 'npc_static_bio+skills'
            ? NpcProfileValues::withExpertise($row['npc_static_bio'], $row['skills'])
            : $row[$source];

        return $value === null || trim($value) === '' ? null : $value;
    }

    /**
     * Reads the catalog rows of the given names from the session's pg_temp.npc_biographies.
     *
     * @param list<string> $names
     * @return array<string, array<string, string|null>>
     */
    private static function catalogRows(Connection $connection, array $names): array
    {
        if ($names === []) {
            return [];
        }
        // Stock relationship text is retained as supplied. CSV relationship input remains ignored.
        $columns = implode(', ', [...self::CATALOG_COLUMNS, 'relationships']);
        $rows = $connection->fetchAllAssociative(
            "SELECT npc_name, {$columns} FROM pg_temp.npc_biographies WHERE npc_name IN (:names)",
            ['names' => $names],
            ['names' => ArrayParameterType::STRING]
        );
        $byName = [];
        foreach ($rows as $row) {
            $byName[(string) $row['npc_name']] = $row;
        }

        return $byName;
    }

    private static function connection(): Connection
    {
        return (self::$instance ?? throw new LogicException(
            'Database::boot() must be called before importing biographies.'
        ))->entityManager->getConnection();
    }
}

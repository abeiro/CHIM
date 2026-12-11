<?php

/**
 * Retires the load fence, guarded registration, persona, protocol-2 capture, inventory and conversation schema,
 * and adds the new core_physical_observation detail table keyed by character_id.
 *
 * Nothing is deleted. The retired tables move with ALTER TABLE ... SET SCHEMA
 * into chevo_retired_20261106, which keeps their rows, owners, indexes,
 * constraints and owned sequences; their foreign keys into other schemas are
 * then dropped, so deleting or pruning live rows never changes an archive.
 * Each dropped column is first copied, with the keys of its row, into
 * chevo_retired_20261106.<table>_columns for every row that holds a value
 * other than the column default. Captured context events, a player character
 * and registration protocol 2 had no live writer; when a database holds them
 * up() refuses before changing anything, instead of turning pending captured
 * events into ordinary ones or dropping the player link.
 *
 * Every step checks the catalog first, so fresh, upgraded and repeated runs
 * are harmless: archived tables and dropped columns are skipped, and a
 * public core_physical_observation of the new shape is never moved. A name
 * already taken in the archive schema, a live foreign key into a retired
 * table, a partly dropped column group or an unknown table shape stops the
 * migration with the transaction rolled back.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261106120000 extends AbstractMigration
{
    private const ARCHIVE = 'chevo_retired_20261106';

    // Retired tables moved as they are; the old core_physical_observation is added only when it has the old shape.
    private const RETIRED = [
        'core_npc_actor_history',
        'core_actor_assignment',
        'core_actor_binding',
        'core_registration_operation',
        'core_persona',
        'core_persona_history',
        'core_player_membership_history',
        'core_save_operation',
        'core_context_reference_slot',
        'core_context_ingest_receipt',
        'core_inventory_observation_state',
        'core_inventory_refresh',
        'core_conversation_delivery',
        'core_conversation_reply',
        'core_conversation_chain',
        'core_conversation_operation',
        'core_conversation_member',
        'core_conversation',
    ];

    // Context events written by the protocol-2 capture path; only that path set these columns away from their defaults.
    private const CAPTURED = 'operation_id IS NOT NULL OR load_generation IS NOT NULL OR client_load_id IS NOT NULL '
        . 'OR capture_seq IS NOT NULL OR origin_envelope IS NOT NULL OR reference_state IS NOT NULL '
        . 'OR NOT recorded_hook_claimed';

    // Dropped columns per live table: kept key columns, the rows archived, rows refused, and the checks and indexes dropped first.
    private const COLUMNS = [
        'core_npc_actor' => [
            'columns' => ['assignment_id', 'assignment_revision'],
            'keys' => ['plugin', 'refid', 'character_id'],
            'primary' => 'plugin, refid',
            'archived' => 'assignment_id IS NOT NULL OR assignment_revision IS NOT NULL',
            'refused' => null,
            'checks' => ['core_npc_actor_assignment_revision_check'],
            'indexes' => [],
        ],
        'core_save_point' => [
            'columns' => ['identity_snapshot_version'],
            'keys' => ['playthrough_id', 'gamets'],
            'primary' => 'playthrough_id, gamets',
            'archived' => 'identity_snapshot_version IS NOT NULL',
            'refused' => null,
            'checks' => ['core_save_point_identity_snapshot_version_check'],
            'indexes' => [],
        ],
        'core_playthrough' => [
            'columns' => ['player_character_id', 'player_context_revision'],
            'keys' => ['playthrough_id'],
            'primary' => 'playthrough_id',
            'archived' => 'player_character_id IS NOT NULL OR player_context_revision <> 0',
            'refused' => 'player_character_id IS NOT NULL',
            'checks' => ['core_playthrough_player_context_revision_check'],
            'indexes' => [],
        ],
        'core_timeline_control' => [
            'columns' => ['load_generation', 'current_client_load_id', 'last_order_gamets', 'guarded_mode', 'registration_protocol'],
            'keys' => ['control_id', 'control_revision'],
            'primary' => 'control_id',
            'archived' => 'TRUE',
            'refused' => 'registration_protocol <> 1',
            'checks' => ['core_timeline_control_registration_protocol'],
            'indexes' => [],
        ],
        'core_context_event' => [
            'columns' => [
                'operation_id', 'load_generation', 'client_load_id', 'capture_seq',
                'origin_envelope', 'reference_state', 'recorded_hook_claimed',
            ],
            'keys' => ['id', 'playthrough_id'],
            'primary' => 'id',
            'archived' => self::CAPTURED,
            'refused' => self::CAPTURED,
            'checks' => ['core_context_event_reference_state_check', 'core_context_event_captured_check'],
            'indexes' => ['ux_context_event_operation', 'ix_context_event_pending', 'ix_context_event_unclaimed'],
        ],
    ];

    // Why each refused value cannot be kept, and what to do first.
    private const REFUSALS = [
        'core_playthrough' => 'a playthrough has player_character_id set; the player character link has no replacement, '
            . 'so clear it (it had no live writer) or keep the previous server',
        'core_timeline_control' => 'registration_protocol is not 1; bound protocol-2 registration has no replacement, '
            . 'so keep the previous server',
        'core_context_event' => 'events hold captured (protocol-2) provenance or unclaimed hooks; archiving them would expose '
            . 'pending captured context as ordinary events, so remove or settle them with the previous server first',
    ];

    // The new table's columns as information_schema reports them: name, data type, nullable.
    private const PHYSICAL_SHAPE = [
        'id bigint NO',
        'character_id integer YES',
        'other_character_id integer YES',
        'kind text NO',
        'gamets bigint NO',
        'gametm bigint NO',
        'payload jsonb NO',
        'context_event_id bigint NO',
        'created_at timestamp with time zone NO',
    ];

    // Names the new table creates in public.
    private const PHYSICAL_NAMES = [
        'core_physical_observation_pkey',
        'core_physical_observation_id_seq',
        'core_physical_observation_context_event_idx',
        'core_physical_observation_character_idx',
    ];

    /**
     * Returns the description shown by the migration tool.
     */
    public function getDescription(): string
    {
        return 'Archive retired fence, registration, persona, capture, inventory and conversation schema; add physical observation details';
    }

    /**
     * Locks and checks everything first, then queues the archive moves, column archives, drops and the new table.
     */
    public function up(Schema $schema): void
    {
        $this->abortIf(
            !$this->connection->isTransactionActive(),
            'Version20261106120000 must run inside the migration transaction; it was left unchanged.'
        );
        $archive = self::ARCHIVE;

        $physical = $this->physicalShape();
        $retired = self::RETIRED;
        if ($physical === 'old') {
            $retired[] = 'core_physical_observation';
        }
        $move = array_values(array_filter($retired, fn (string $table): bool => $this->exists("public.{$table}")));
        $live = array_values(array_filter(array_keys(self::COLUMNS), fn (string $table): bool => $this->exists("public.{$table}")));
        $locked = array_merge($live, $move, $physical === 'new' ? ['core_physical_observation'] : []);
        if ($locked !== []) {
            $this->connection->executeStatement(
                'LOCK TABLE ' . implode(', ', array_map(static fn (string $table): string => "public.{$table}", $locked))
                . ' IN ACCESS EXCLUSIVE MODE'
            );
        }

        if ($move !== []) {
            $this->checkMovable($move);
        }

        $drop = [];
        foreach (self::COLUMNS as $table => $spec) {
            $present = $this->connection->fetchFirstColumn(
                "SELECT column_name FROM information_schema.columns WHERE table_schema = 'public' AND table_name = :table "
                . 'AND column_name = ANY(CAST(:columns AS text[]))',
                ['table' => $table, 'columns' => '{' . implode(',', $spec['columns']) . '}']
            );
            if ($present === []) {
                continue;
            }
            $this->abortIf(
                count($present) !== count($spec['columns']),
                "public.{$table} has only some of the retired columns (" . implode(', ', $present) . '); restore the full set '
                . 'from a backup taken before this migration or drop the rest by hand; it was left unchanged.'
            );
            $this->abortIf(
                $this->exists("{$archive}.{$table}_columns"),
                "{$archive}.{$table}_columns already exists while public.{$table} still has its retired columns; "
                . 'rename or remove that archive table first; it was left unchanged.'
            );
            $this->abortIf(
                $spec['refused'] !== null
                    && $this->connection->fetchOne("SELECT 1 FROM public.{$table} WHERE {$spec['refused']} LIMIT 1") !== false,
                "Version20261106120000 cannot run: public.{$table}: " . (self::REFUSALS[$table] ?? '') . '; it was left unchanged.'
            );
            $drop[$table] = $spec;
        }

        if ($physical !== 'new') {
            // Indexes of an old table count as free: they move to the archive with it.
            $taken = $this->connection->fetchFirstColumn(
                "SELECT c.relname FROM pg_class c WHERE c.relnamespace = 'public'::regnamespace "
                . 'AND c.relname = ANY(CAST(:names AS text[])) AND NOT EXISTS (SELECT 1 FROM pg_index x '
                . "WHERE x.indexrelid = c.oid AND x.indrelid = to_regclass('public.core_physical_observation')) ORDER BY 1",
                ['names' => '{' . implode(',', self::PHYSICAL_NAMES) . '}']
            );
            $this->abortIf(
                $taken !== [],
                'public already holds ' . implode(', ', $taken) . ', which the new core_physical_observation needs; '
                . 'rename or remove them first; it was left unchanged.'
            );
        }

        $this->addSql("CREATE SCHEMA IF NOT EXISTS {$archive}");
        foreach ($move as $table) {
            $this->addSql("ALTER TABLE public.{$table} SET SCHEMA {$archive}");
        }
        // Archives keep their rows when live rows they pointed at are deleted; references among archived tables stay.
        $this->addSql(
            'DO $$ DECLARE r RECORD; BEGIN '
            . 'FOR r IN SELECT c.conname, c.conrelid::regclass AS rel FROM pg_constraint c '
            . 'JOIN pg_class t ON t.oid = c.conrelid JOIN pg_class f ON f.oid = c.confrelid '
            . "WHERE c.contype = 'f' AND t.relnamespace = '{$archive}'::regnamespace AND f.relnamespace <> t.relnamespace LOOP "
            . "EXECUTE format('ALTER TABLE %s DROP CONSTRAINT %I', r.rel, r.conname); "
            . 'END LOOP; END $$'
        );

        foreach ($drop as $table => $spec) {
            $this->addSql(
                "CREATE TABLE {$archive}.{$table}_columns AS SELECT "
                . implode(', ', array_merge($spec['keys'], $spec['columns']))
                . " FROM public.{$table} WHERE {$spec['archived']}"
            );
            $this->addSql("ALTER TABLE {$archive}.{$table}_columns ADD PRIMARY KEY ({$spec['primary']})");
            foreach ($spec['indexes'] as $index) {
                $this->addSql("DROP INDEX IF EXISTS public.{$index}");
            }
            $this->addSql(
                "ALTER TABLE public.{$table} "
                . implode(', ', array_merge(
                    array_map(static fn (string $check): string => "DROP CONSTRAINT IF EXISTS {$check}", $spec['checks']),
                    array_map(static fn (string $column): string => "DROP COLUMN {$column}", $spec['columns'])
                ))
            );
        }

        if ($physical !== 'new') {
            $this->addSql(
                'CREATE TABLE public.core_physical_observation ('
                . 'id BIGSERIAL NOT NULL, character_id INTEGER DEFAULT NULL, other_character_id INTEGER DEFAULT NULL, '
                . 'kind TEXT NOT NULL, gamets BIGINT NOT NULL, gametm BIGINT NOT NULL, payload JSONB NOT NULL, '
                . 'context_event_id BIGINT NOT NULL, created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
                . 'CONSTRAINT core_physical_observation_pkey PRIMARY KEY (id), '
                . "CONSTRAINT core_physical_observation_kind CHECK (kind IN ('item_transfer', 'equip_change')), "
                . 'CONSTRAINT core_physical_observation_context_event_fk FOREIGN KEY (context_event_id) '
                . 'REFERENCES public.core_context_event (id) ON DELETE CASCADE'
                . ')'
            );
            $this->addSql(
                'CREATE UNIQUE INDEX core_physical_observation_context_event_idx ON public.core_physical_observation (context_event_id)'
            );
            $this->addSql(
                'CREATE INDEX core_physical_observation_character_idx ON public.core_physical_observation (character_id, gamets)'
            );
        }
    }

    /**
     * Refuses to run: rows written after up() have no fence, assignment or capture values to put back.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261106120000 cannot be reverted: physical observation details, events, actor links and saves written '
            . 'after it have no fence, assignment or capture values, so recreated columns would hold invented values. '
            . 'To go back, restore the pg_dump taken before this migration and run the previous server. The retired '
            . 'tables and the dropped column values stay in schema ' . self::ARCHIVE . ' (<table>_columns for columns) '
            . 'for a manual restore.'
        );
    }

    /**
     * Tells whether public.core_physical_observation is missing, of the old B3 shape, or of the new shape; refuses any other shape.
     */
    private function physicalShape(): string
    {
        if (!$this->exists('public.core_physical_observation')) {
            return 'missing';
        }
        $columns = $this->connection->fetchFirstColumn(
            "SELECT column_name || ' ' || data_type || ' ' || is_nullable FROM information_schema.columns "
            . "WHERE table_schema = 'public' AND table_name = 'core_physical_observation'"
        );
        $expected = self::PHYSICAL_SHAPE;
        sort($columns);
        sort($expected);
        if ($columns === $expected) {
            return 'new';
        }
        $names = array_map(static fn (string $column): string => strtok($column, ' '), $columns);
        $this->abortIf(
            !in_array('operation_id', $names, true) || !in_array('subject_slot', $names, true)
                || !in_array('binding_id', $names, true) || in_array('id', $names, true),
            'public.core_physical_observation has neither the retired B3 shape nor the new shape; '
            . 'rename or remove it first; it was left unchanged.'
        );

        return 'old';
    }

    /**
     * Refuses to move tables whose names, index names or sequence names are taken in the archive, or that live tables reference.
     *
     * @param list<string> $tables
     */
    private function checkMovable(array $tables): void
    {
        $archive = self::ARCHIVE;
        $regclasses = '{' . implode(',', array_map(static fn (string $table): string => "public.{$table}", $tables)) . '}';

        $taken = $this->connection->fetchFirstColumn(
            'SELECT x.name FROM ('
            . 'SELECT unnest(CAST(:names AS text[])) AS name '
            . 'UNION SELECT i.relname FROM pg_index ix JOIN pg_class i ON i.oid = ix.indexrelid '
            . 'WHERE ix.indrelid = ANY(CAST(:tables AS regclass[])) '
            . 'UNION SELECT s.relname FROM pg_depend d JOIN pg_class s ON s.oid = d.objid '
            . "WHERE d.classid = 'pg_class'::regclass AND d.refobjid = ANY(CAST(:tables AS regclass[])) AND s.relkind = 'S'"
            . ') x WHERE EXISTS (SELECT 1 FROM pg_class c JOIN pg_namespace n ON n.oid = c.relnamespace '
            . 'WHERE n.nspname = :archive AND c.relname = x.name) '
            . 'OR EXISTS (SELECT 1 FROM pg_type t JOIN pg_namespace n ON n.oid = t.typnamespace '
            . 'WHERE n.nspname = :archive AND t.typname = x.name) ORDER BY 1',
            ['names' => '{' . implode(',', $tables) . '}', 'tables' => $regclasses, 'archive' => $archive]
        );
        $this->abortIf(
            $taken !== [],
            "{$archive} already holds " . implode(', ', $taken) . ', which the retired tables still in public need; '
            . 'rename or remove those archive objects first; it was left unchanged.'
        );

        $references = $this->connection->fetchFirstColumn(
            "SELECT c.conrelid::regclass::text || '.' || c.conname FROM pg_constraint c "
            . "WHERE c.contype = 'f' AND c.confrelid = ANY(CAST(:tables AS regclass[])) "
            . 'AND NOT c.conrelid = ANY(CAST(:tables AS regclass[])) ORDER BY 1',
            ['tables' => $regclasses]
        );
        $this->abortIf(
            $references !== [],
            'Live foreign keys reference retired tables (' . implode(', ', $references) . '); '
            . 'drop them first; it was left unchanged.'
        );
    }

    /**
     * Tells whether a schema-qualified relation exists.
     */
    private function exists(string $name): bool
    {
        return $this->connection->fetchOne('SELECT to_regclass(:name)', ['name' => $name]) !== null;
    }
}

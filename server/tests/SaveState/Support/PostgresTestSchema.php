<?php

/**
 * Creates the application tables in a temporary PostgreSQL schema, for code that relies on PostgreSQL SQL.
 *
 * The schema gets a random name inside the dedicated test database named by
 * CHIM_TEST_DATABASE_URL and is dropped afterwards. The database in
 * config/config.inc.php is never used: without a test database, the tests
 * that need PostgreSQL are skipped (see tests/README.md).
 */
declare(strict_types=1);

namespace Chim\Tests\SaveState\Support;

use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\OghmaCatalogState;
use DateTimeImmutable;
use DateTimeZone;
use Doctrine\DBAL\Connection;
use Doctrine\DBAL\DriverManager;
use Doctrine\DBAL\Schema\Schema;
use Doctrine\ORM\EntityManager;
use Doctrine\ORM\ORMSetup;
use Doctrine\ORM\Tools\SchemaTool;
use PHPUnit\Framework\Assert;
use Psr\Log\NullLogger;
use Throwable;

final class PostgresTestSchema
{
    // Names the dedicated test database, as postgresql://user:password@host:port/database.
    public const URL_VARIABLE = 'CHIM_TEST_DATABASE_URL';

    // Set to 1 to let the test database share a server with a live chim database.
    public const SHARE_LIVE_SERVER_VARIABLE = 'CHIM_TEST_SHARE_LIVE_SERVER';

    // chim configs whose PostgreSQL server the tests stay off: this checkout's and the installed runtime's.
    private const LIVE_CONFIGS = [
        __DIR__ . '/../../../config/config.inc.php',
        '/opt/chim/config/config.inc.php',
    ];

    // Tables whose checks, cascading and self-referencing keys and clock defaults no mapping can
    // express; their real migrations create them instead of the schema tool.
    private const MIGRATED_TABLES = [
        'Version20261108230000' => ['core_relationship_checkpoint'],
        'Version20261108231000' => ['core_relationship_session', 'core_relationship_output_proof'],
        'Version20261108232000' => ['core_relationship_batch'],
        'Version20261109024100' => ['core_narrator_definition', 'core_narrator_transcript', 'core_narrator_checkpoint', 'core_narrator_generation'],
        'Version20261120174200' => ['core_reply_rating'],
        // Adds the session's retention columns; the playthrough pointer it adds is already mapped.
        'Version20261125090000' => [],
        'Version20261125180000' => ['core_director_scene_note'],
        'Version20261126100000' => ['core_npc_task', 'core_npc_task_progress', 'core_npc_task_save_mark'],
        'Version20261126173100' => ['core_npc_schedule'],
        'Version20261126173200' => ['core_npc_schedule_occurrence', 'core_npc_schedule_save_mark'],
        'Version20261127140000' => ['core_action_metadata'],
        'Version20261127190000' => ['core_come_closer_issued'],
        'Version20261127210000' => [],
        'Version20261127220000' => [],
        'Version20261127230000' => [],
        'Version20261128021000' => [],
        'Version20261128021100' => [],
        'Version20261128021200' => [],
        'Version20261128021300' => [],
        'Version20261128021400' => [],
        'Version20261128021500' => [],
        'Version20261128021600' => [],
        'Version20261128021900' => [],
        'Version20261128022000' => ['core_director_scene_plan'],
        'Version20261128030200' => ['core_npc_profile_revision'],
        'Version20261128030300' => ['core_relationship_source_lock'],
        'Version20261128030400' => ['core_relationship_change'],
        // Adds the nullable parent of a new checkpoint. Existing rows stay parentless.
        'Version20261128030500' => [],
        // Stores signed significance beside a staged public reason. Existing rows stay without one.
        'Version20261128030600' => [],
        'Version20261128030700' => [],
        // The bounded Oghma retrieval audit, written with raw SQL; no mapping covers it.
        'Version20261128041300' => ['core_oghma_audit'],
        'Version20261128041400' => ['core_relationship_checkpoint_change'],
        'Version20261128060000' => ['core_action_offer_capture'],
        'Version20261128061000' => ['core_interact_composition'],
        'Version20261128062000' => [
            'core_bgl_encounter',
            'core_bgl_encounter_participant',
            'core_bgl_encounter_hold',
            'core_bgl_encounter_loot',
            'core_bgl_encounter_receipt',
            'core_bgl_encounter_transition',
        ],
        'Version20261128070000' => ['core_npc_greeting'],
        'Version20261128071000' => ['core_bgl_letter_courier_receipt'],
        'Version20261128120000' => ['core_bgl_conversation'],
        'Version20261128190700' => ['core_npc_schedule_execution'],
        'Version20261231200000' => [],
        'Version20261128203000' => ['core_npc_task_destination_run'],
        'Version20261128150000' => ['core_npc_biography_request', 'core_npc_dynamic_profile_history'],
        'Version20261128160000' => [],
        'Version20261129200000' => ['core_bgl_merchant'],
        // Widens the courier receipt states and adds their real time; the letter columns it adds are already mapped.
        'Version20261130210000' => [],
        // The offline narrator tables, which the next migration widens; their checks and triggers have no mapping.
        'Version20261128030000' => ['core_narrator_authored'],
        'Version20261128040000' => ['core_narrator_observed'],
        'Version20261128120100' => ['core_narrator_draft'],
        // The quest milestones and dynamic Oghma updates, which every save and load cuts back; no mapping covers them.
        'Version20261201120000' => ['core_game_milestone', 'core_oghma_update'],
        'Version20261201130000' => ['core_oghma_update_rule'],
        'Version20261201140000' => [],
        'Version20261201150000' => [],
        'Version20261201160000' => [],
        // Timeline branch tables and the archive trigger on every timeline table; no mapping covers them.
        'Version20261202090000' => [],
        // Adds the load, age and cancellation of narrator generation claims.
        'Version20261202130000' => [],
        // Adds offline retire, the optional narrator settings, next-load drafts and the witnessed selection.
        'Version20261202130100' => [],
        // Caps the offline narrator rows at 128, retired ones included.
        'Version20261202140000' => [],
        // Merges the requested, wait and Background Life diary tables into core_npc_diary (mapped by AbstractNpcDiary).
        'Version20261202190000' => ['core_npc_diary'],
        // The Oghma subject bindings, whose checks no mapping can express.
        'Version20261202233000' => ['core_oghma_subject'],
        // The Oghma reader tags of NPCs with an article.
        'Version20261203100000' => ['core_oghma_reader_tags'],
        // Store memory edits and their undo records in the same audit table as the server.
        'Version20261204090000' => [],
        // Adds the unfulfilled intent column and the action-outcome indexes (mapped by AbstractActionOfferCapture).
        'Version20261204120000' => [],
        // Adds the action offer policy column beside the metadata overrides.
        'Version20261205100000' => [],
        // Lets the shared issued table hold the inventory and gift menus.
        'Version20261206090000' => [],
        // Adds the forced flag of queued dynamic profile requests.
        'Version20261207160000' => [],
        // The quest milestones and dynamic Oghma appends, then the gameplay rows, contact days and cursors; their
        // checks, cascades and partial indexes have no mapping.
        'Version20261201120000' => ['core_game_milestone', 'core_oghma_update'],
        'Version20261205090000' => ['core_oghma_gameplay_contact', 'core_oghma_gameplay_state'],
        // Adds the Background Life and party cursors to core_oghma_gameplay_state.
        'Version20261207090000' => [],
        // Allows the narrator action receipts, whose rows hold no character.
        'Version20261208120000' => [],
        // The vanilla quest rules and decision log, whose rule shapes and seeds no mapping covers; then the allow rules and run index.
        'Version20261201090000' => ['core_vanilla_quest_rule', 'core_vanilla_quest_decision'],
        'Version20261208173000' => [],
        // Trigger rules, their fires and the automatic director's moments; their checks have no mapping.
        'Version20261208230000' => ['core_trigger_rule', 'core_trigger_fire', 'core_director_moment'],
        // The save-aware plugin store, written with raw SQL and archived by the timeline trigger; the
        // npc_settings column it adds to core_plugins is dropped again by Version20261221090000.
        'Version20261210131500' => ['core_plugin_save_store'],
        // Plugin game pushes and NPC overrides, written with raw SQL; their checks have no mapping.
        'Version20261210160000' => ['core_plugin_request', 'core_plugin_override'],
        // Plugin event tags, written with raw SQL; their check and cascade have no mapping.
        'Version20261211090000' => ['core_plugin_event_tag'],
        // Actor state facts the game sets, written with raw SQL; no mapping covers them.
        'Version20261211120000' => ['core_plugin_actor_state'],
        // Widens the checkpoint change source check to plugin; no new table.
        'Version20261211130000' => [],
        // Widens the plugin push kind check to say and interrupt; no new table.
        'Version20261213090000' => [],
        // Adds core_memory.plugin_id, already mapped; no new table.
        'Version20261214090000' => [],
        // Widens the plugin push kind check to letter; no new table.
        'Version20261216090000' => [],
        // Widens the push kind check to director and the director moment source to plugin; no new table.
        'Version20261217090000' => [],
        // Adds core_npc_actor.is_essential, already mapped; no new table.
        'Version20261218090000' => [],
        // Drops core_plugins.npc_settings and the queued events of removed hooks; no new table.
        'Version20261221090000' => [],
        // Narrows the plugin push kind check, without 'comment'; no new table.
        'Version20261221100000' => [],
        // Renames the extension tables, columns and values to plugin; no new table.
        'Version20261222090000' => [],
        'Version20261224090000' => ['core_scene_note'],
        // Chat modes with their checks and guard trigger, seeded Standard and Powerful.
        'Version20261231090000' => ['core_chat_mode'],
        'Version20261231100000' => [],
        'Version20261231110000' => ['core_tts_filler'],
        'Version20261231120000' => [],
        'Version20270102083000' => [],
        'Version20270102084000' => [],
        // Rumor lifetimes, renewals, unjudged and manual rumors on core_oghma_update; no new table.
        'Version20270113090000' => [],
        // The daily rumor scanner's marker per playthrough and game day.
        'Version20270113100000' => ['core_oghma_rumor_scan'],
        'Version20261231140000' => ['core_music_connector'],
        'Version20261231150000' => ['core_bard_song'],
        'Version20261231160000' => ['core_bard_song'],
        'Version20261231170000' => [],
        'Version20261231180000' => [],
        'Version20261231190000' => ['core_gesture_clip'],
        'Version20261231190050' => ['core_character_creation'],
        'Version20261231190100' => ['core_creator_item_scan'],
        'Version20261231190200' => [],
        // Widens the milestone kind check to hold_jarl and rekeys it; no new table.
        'Version20261231200500' => [],
        // Widens the milestone kind check to house_owned and hold_bounty and keys them; no new table.
        'Version20261231210000' => [],
        // Imported action definitions from CSV files, written with raw SQL; their checks have no mapping.
        'Version20270103090000' => ['core_action_import'],
        // Moves both action tables into core_action (shipped defaults) and core_action_custom, with a combined view.
        'Version20270104090000' => ['core_action', 'core_action_custom'],
        // Deletes imported CSV actions and drops their columns from core_action_custom; no new table.
        'Version20270105090000' => [],
        // Plugin actor facts kept until cleared, per playthrough.
        'Version20270114090000' => ['core_plugin_actor_fact'],
        'Version20270120090000' => ['core_npc_biography_stock'],
        'Version20270121090000' => ['core_npc_biography_name'],
        'Version20270123090000' => [],
        // NPC plans: the assistant's multi-step NPC errands.
        'Version20261216040000' => ['core_npc_plan'],
        // NPC scripts share core_npc_plan (kind 'script'); no new table.
        'Version20261216230000' => [],
        // Saved NPC scripts (every playthrough) and their triggers (one playthrough).
        'Version20270203090000' => ['core_npc_script_def', 'core_npc_script_trigger'],
        // Adds the plugin owner and plugin-hidden marker to offline narrator rows; no new table.
        'Version20270210120000' => [],
        // Widens the plugin push kind check to core_event; no new table.
        'Version20270216090000' => [],
        // Adds the plugin owner to saved NPC scripts and their triggers; no new table.
        'Version20270216150000' => [],
        // NPC script triggers on context events and core happenings, and their happening queue.
        'Version20270217120000' => ['core_npc_trigger_happening'],
        // Adds the player meeting columns and their checks to core_npc_schedule, and the meeting evidence to
        // core_npc_schedule_occurrence; no new table.
        'Version20270217130000' => [],
        // Adds the linked meetup columns (meet_partner_id, meet_link), their check and index to core_npc_schedule, and
        // reach_refused_at to core_npc_schedule_occurrence; no new table.
        'Version20270217140000' => [],
        // Recent firings of NPC script triggers, a column of core_npc_script_trigger; no new table.
        'Version20270218090000' => [],
        // Who added each NPC script trigger, a column of core_npc_script_trigger; no new table.
        'Version20270219120000' => [],
        // The Background Life price cache of items, written with raw SQL; its expression index has no mapping.
        'Version20270222173500' => ['core_bgl_item_price'],
        // Plugin event marks and change records, written with raw SQL; their checks and cascade have no mapping.
        'Version20270223120000' => ['core_plugin_event_mark', 'core_plugin_change'],
        // The plugin write allowlist: Oghma row-level security and the plugins_data trigger; no mapping covers them.
        'Version20270224090000' => [],
        // Keeps plugin SQL off the Oghma rows of its content.lore; a policy only.
        'Version20270225090000' => [],
        // Renames action rule fields and return-message tokens in saved rows.
        'Version20270227090000' => [],
        // Marks the NPC scripts a plugin saved at run time.
        'Version20270227100000' => [],
        // Lets a narrator's settings hold narrator_actions_enabled; a check only.
        'Version20270301090000' => [],
        // Admits the narrator NPC action receipts and adds their ledger, whose checks no mapping covers.
        'Version20270301100000' => ['core_narrator_npc_action'],
        // Adds core_vanilla_quest_decision.ran_at, which the run cap counts; no new table.
        'Version20270305110000' => [],
    ];

    // Mapped tables and columns under their names before Version20261222090000, which the older migrations above
    // still use. create() gives them these names before running the migrations, and that migration renames them back.
    private const PRE_PLUGIN_TABLES = [
        'core_plugins' => 'core_extensions',
        'core_plugin_events' => 'core_extension_events',
        'core_plugin_migrations' => 'core_extension_migrations',
        'core_plugin_store' => 'core_extension_store',
    ];
    private const PRE_PLUGIN_COLUMNS = [
        ['core_extension_events', 'plugin_id', 'extension_id'],
        ['core_extension_migrations', 'plugin_id', 'extension_id'],
        ['core_extension_store', 'plugin_id', 'extension_id'],
        ['core_memory', 'plugin_id', 'extension_id'],
        ['core_npc', 'plugins_data', 'extensions_data'],
    ];

    /**
     * Keeps the connection and the temporary schema name; use create() to make one.
     */
    private function __construct(
        public readonly Connection $connection,
        private readonly string $schema,
        public readonly bool $hasMemorySearch = false,
    ) {
    }

    /**
     * Creates the schema and tables and boots the application database layer on them.
     *
     * Skips the running test when no test database is configured, when it names
     * the database in config/config.inc.php, or when it cannot be reached.
     */
    public static function create(): self
    {
        $parameters = self::connectionParameters();
        Database::registerTypes();
        $configuration = ORMSetup::createAttributeMetadataConfiguration([__DIR__ . '/../../../core/entities/base'], true);
        $configuration->enableNativeLazyObjects(true);
        try {
            $connection = DriverManager::getConnection($parameters, $configuration);
            $schema = 'chim_test_' . bin2hex(random_bytes(6));
            $connection->executeStatement("CREATE SCHEMA {$schema}");
            // public stays on the path for the pgvector types, which live there.
            $connection->executeStatement("SET search_path TO {$schema}, public");
        } catch (Throwable $error) {
            Assert::markTestSkipped(sprintf(
                'The PostgreSQL test database in %s is not reachable: %s',
                self::URL_VARIABLE,
                $error->getMessage()
            ));
        }

        $entityManager = new EntityManager($connection, $configuration);
        $migrated = array_merge(...array_values(self::MIGRATED_TABLES));
        (new SchemaTool($entityManager))->createSchema(array_values(array_filter(
            $entityManager->getMetadataFactory()->getAllMetadata(),
            static fn ($metadata): bool => !in_array($metadata->getTableName(), $migrated, true)
        )));
        foreach (self::PRE_PLUGIN_TABLES as $table => $old) {
            $connection->executeStatement("ALTER TABLE {$table} RENAME TO {$old}");
        }
        foreach (self::PRE_PLUGIN_COLUMNS as [$table, $column, $old]) {
            $connection->executeStatement("ALTER TABLE {$table} RENAME COLUMN {$column} TO {$old}");
        }
        self::runMigrations($connection);
        // The migration seeds the single timeline control row; the mappings cannot, so it is seeded here.
        $connection->executeStatement('INSERT INTO core_timeline_control (control_id, updated_at) VALUES (1, NOW())');
        // A mapping cannot express a CHECK, so the migration's check on the physical detail kind is added here.
        $connection->executeStatement(
            "ALTER TABLE core_physical_observation ADD CONSTRAINT core_physical_observation_kind CHECK (kind IN ('item_transfer', 'equip_change'))"
        );
        Database::bootWith($entityManager);

        return new self($connection, $schema, self::addMemorySearchColumns($connection));
    }

    /**
     * Returns the DBAL connection parameters of the dedicated test database, or skips the running test.
     *
     * The parameters come from CHIM_TEST_DATABASE_URL only. The test is
     * skipped when it is unset or malformed, when it names the same
     * database as config/config.inc.php, which on a dev box is the live one,
     * or when it points at the same PostgreSQL server as a chim config,
     * unless CHIM_TEST_SHARE_LIVE_SERVER=1.
     *
     * @return array{driver: 'pdo_pgsql', host: string, port: int, dbname: string, user: string, password: string, sslmode: string}
     */
    public static function connectionParameters(): array
    {
        $url = getenv(self::URL_VARIABLE);
        if (!is_string($url) || trim($url) === '') {
            Assert::markTestSkipped(sprintf(
                '%s is not set. PostgreSQL tests need a dedicated test database; see tests/README.md.',
                self::URL_VARIABLE
            ));
        }
        $parts = parse_url(trim($url));
        $database = is_array($parts) ? rawurldecode(ltrim((string) ($parts['path'] ?? ''), '/')) : '';
        if (!is_array($parts) || !in_array($parts['scheme'] ?? '', ['postgres', 'postgresql'], true) || $database === '') {
            Assert::markTestSkipped(sprintf(
                '%s must look like postgresql://user:password@host:5432/database; see tests/README.md.',
                self::URL_VARIABLE
            ));
        }
        $liveConfig = __DIR__ . '/../../../config/config.inc.php';
        if (is_file($liveConfig)) {
            $live = require $liveConfig;
            if (is_array($live) && strcasecmp((string) ($live['database'] ?? ''), $database) === 0) {
                Assert::markTestSkipped(sprintf(
                    '%s names "%s", the database in config/config.inc.php. Use a separate test database; see tests/README.md.',
                    self::URL_VARIABLE,
                    $database
                ));
            }
        }
        $host = (string) ($parts['host'] ?? '127.0.0.1');
        $port = (int) ($parts['port'] ?? 5432);
        $liveServer = self::liveServerSharedWith($host, $port);
        if ($liveServer !== null && getenv(self::SHARE_LIVE_SERVER_VARIABLE) !== '1') {
            Assert::markTestSkipped(sprintf(
                '%s points at %s:%d, the PostgreSQL server of %s. Test databases there fill the live server\'s write-ahead log; use a separate server or cluster (see tests/README.md), or set %s=1 to accept that.',
                self::URL_VARIABLE,
                $host,
                $port,
                $liveServer,
                self::SHARE_LIVE_SERVER_VARIABLE
            ));
        }
        parse_str((string) ($parts['query'] ?? ''), $query);

        return [
            'driver' => 'pdo_pgsql',
            'host' => $host,
            'port' => $port,
            'dbname' => $database,
            'user' => rawurldecode((string) ($parts['user'] ?? '')),
            'password' => rawurldecode((string) ($parts['pass'] ?? '')),
            'sslmode' => is_string($query['sslmode'] ?? null) ? $query['sslmode'] : 'disable',
        ];
    }

    /**
     * Returns the path of the chim config whose PostgreSQL server is at this host and port, or null.
     */
    private static function liveServerSharedWith(string $host, int $port): ?string
    {
        foreach (self::LIVE_CONFIGS as $path) {
            if (!is_file($path) || !is_readable($path)) {
                continue;
            }
            $live = require $path;
            if (!is_array($live)) {
                continue;
            }
            $liveHost = (string) ($live['host'] ?? '127.0.0.1');
            $livePort = (int) ($live['port'] ?? 5432);
            if ($livePort === $port && self::sameHost($liveHost, $host)) {
                return $path;
            }
        }

        return null;
    }

    /**
     * Compares two host names, treating every loopback spelling as the same host.
     */
    private static function sameHost(string $first, string $second): bool
    {
        $loopback = ['', 'localhost', '127.0.0.1', '::1', '[::1]'];
        $first = strtolower(trim($first));
        $second = strtolower(trim($second));
        if (in_array($first, $loopback, true) && in_array($second, $loopback, true)) {
            return true;
        }

        return $first === $second;
    }

    /**
     * Creates the migration-owned tables by running those migrations' own SQL, in order.
     *
     * Each transactional migration runs in its own transaction, as the migrations tool runs it,
     * because LOCK TABLE and similar statements fail outside one.
     */
    private static function runMigrations(Connection $connection): void
    {
        foreach (array_keys(self::MIGRATED_TABLES) as $version) {
            require_once __DIR__ . "/../../../core/dbmanager/migrations/{$version}.php";
            $class = "Chim\\Migrations\\{$version}";
            $migration = new $class($connection, new NullLogger());
            $run = static function () use ($connection, $migration): void {
                $migration->up(new Schema());
                foreach ($migration->getSql() as $query) {
                    $connection->executeStatement($query->getStatement(), $query->getParameters(), $query->getTypes());
                }
                $migration->postUp(new Schema());
            };
            if ($migration->isTransactional()) {
                $connection->transactional($run);
            } else {
                $run();
            }
        }
    }

    /**
     * Adds the core_memory search columns, which are not mapped, as the migration does; returns false without pgvector.
     *
     * Tests of memory search skip themselves when this returns false, so the
     * other tests still run on a PostgreSQL without the extension.
     */
    private static function addMemorySearchColumns(Connection $connection): bool
    {
        try {
            $connection->executeStatement('CREATE EXTENSION IF NOT EXISTS vector SCHEMA public');
            $connection->executeStatement(
                'ALTER TABLE core_memory '
                . "ADD COLUMN search_fts tsvector GENERATED ALWAYS AS ("
                . "setweight(to_tsvector('simple'::regconfig, coalesce(text, '')), 'A') || "
                . "setweight(to_tsvector('simple'::regconfig, coalesce(tags, '')), 'B')) STORED, "
                . 'ADD COLUMN embedding_384 vector(384) DEFAULT NULL, '
                . 'ADD COLUMN embedding_model TEXT DEFAULT NULL, '
                . 'ADD COLUMN embedded_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL'
            );
        } catch (Throwable) {
            return false;
        }

        return true;
    }

    /**
     * Adds the Oghma state row as the migration does, then imports the given articles as a small test catalog.
     *
     * The tables come from the mapping, which has no state row, so a context
     * for an NPC fails with oghma_catalog_not_imported until this runs. With
     * no articles the catalog is imported but empty: every NPC knows nothing.
     *
     * @param list<array<string, string>> $articles Each with topic and any article columns; the others stay empty.
     */
    public function importOghmaCatalog(array $articles = []): void
    {
        $this->connection->executeStatement('INSERT INTO core_oghma_catalog_state (id) VALUES (1) ON CONFLICT (id) DO NOTHING');
        $empty = array_fill_keys(
            ['aliases', 'retrieval_phrases', 'basic_text', 'basic_tags', 'advanced_text', 'advanced_tags', 'keywords', 'category'],
            ''
        );
        $rows = array_map(
            static fn (array $article): array => $article + $empty + ['row_sha256' => hash('sha256', json_encode($article, JSON_THROW_ON_ERROR))],
            $articles
        );
        OghmaCatalogState::importCatalog([
            'catalog_version' => 'test-catalog',
            'articles_sha256' => str_repeat('0', 64),
            'manifest_sha256' => str_repeat('0', 64),
            'row_count' => count($rows),
            'rows' => $rows,
        ], new DateTimeImmutable('now', new DateTimeZone('UTC')));
    }

    /**
     * Drops the temporary schema and everything in it, and the plugin schemas (plugin_<id>) a test made beside it.
     */
    public function drop(): void
    {
        foreach ($this->connection->fetchFirstColumn("SELECT nspname FROM pg_namespace WHERE nspname LIKE 'plugin\\_%'") as $plugin) {
            $this->connection->executeStatement('DROP SCHEMA ' . $this->connection->quoteSingleIdentifier((string) $plugin) . ' CASCADE');
        }
        $this->connection->executeStatement("DROP SCHEMA {$this->schema} CASCADE");
        $this->connection->close();
    }
}

<?php

/**
 * Drops columns nothing reads: core_profiles.default_npc and default_narrator,
 * core_dialogue_request.dialogue_text (a copy of request_payload.dialogue.text),
 * core_server.last_client_connected (never written) and the five retired
 * retrieval columns of core_oghma_custom.
 *
 * Before the Oghma columns go, every row that holds a value other than the
 * column default is copied, with its topic, into
 * chevo_retired_20261209.core_oghma_custom_columns. The schema and table are
 * created only when such a row exists. Nothing reads the archive; it is kept
 * for a manual restore.
 *
 * Every step checks the catalog first, so fresh, upgraded and repeated runs are
 * harmless. A partly dropped Oghma column group, or an archive table that
 * already exists while the columns are still there, stops the migration with
 * the transaction rolled back.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261210010000 extends AbstractMigration
{
    private const ARCHIVE = 'chevo_retired_20261209';

    private const OGHMA_COLUMNS = ['known_by_races', 'known_by_factions', 'always_include', 'version_key', 'version_priority'];

    // Oghma rows that hold anything other than the column defaults.
    private const OGHMA_SET = 'known_by_races IS NOT NULL OR known_by_factions IS NOT NULL OR always_include '
        . 'OR version_key IS NOT NULL OR version_priority <> 0';

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Drop unused profile flags, dialogue_text, last_client_connected and the retired Oghma columns, archiving set Oghma values';
    }

    /**
     * Archives set Oghma values when there are any, then drops the columns.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE public.core_profiles DROP COLUMN IF EXISTS default_npc, DROP COLUMN IF EXISTS default_narrator');
        $this->addSql('ALTER TABLE public.core_dialogue_request DROP COLUMN IF EXISTS dialogue_text');
        $this->addSql('ALTER TABLE public.core_server DROP COLUMN IF EXISTS last_client_connected');

        $present = $this->connection->fetchFirstColumn(
            "SELECT column_name FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_oghma_custom' AND column_name = ANY(CAST(:columns AS text[]))",
            ['columns' => '{' . implode(',', self::OGHMA_COLUMNS) . '}']
        );
        if ($present === []) {
            return;
        }
        $this->abortIf(
            count($present) !== count(self::OGHMA_COLUMNS),
            'public.core_oghma_custom has only some of the retired columns (' . implode(', ', $present) . '); restore the '
            . 'full set from a backup taken before this migration or drop the rest by hand; it was left unchanged.'
        );

        $archive = self::ARCHIVE . '.core_oghma_custom_columns';
        $set = $this->connection->fetchOne('SELECT 1 FROM public.core_oghma_custom WHERE ' . self::OGHMA_SET . ' LIMIT 1') !== false;
        if ($set) {
            $this->abortIf(
                $this->connection->fetchOne('SELECT to_regclass(:name)', ['name' => $archive]) !== null,
                "{$archive} already exists while public.core_oghma_custom still has its retired columns; "
                . 'rename or remove that archive table first; it was left unchanged.'
            );
            $this->addSql('CREATE SCHEMA IF NOT EXISTS ' . self::ARCHIVE);
            $this->addSql(
                "CREATE TABLE {$archive} AS SELECT topic, " . implode(', ', self::OGHMA_COLUMNS)
                . ' FROM public.core_oghma_custom WHERE ' . self::OGHMA_SET
            );
            $this->addSql("ALTER TABLE {$archive} ADD PRIMARY KEY (topic)");
        }

        $this->addSql('DROP INDEX IF EXISTS public.core_oghma_custom_version_key_idx');
        $this->addSql('DROP INDEX IF EXISTS public.core_oghma_custom_always_idx');
        $this->addSql(
            'ALTER TABLE public.core_oghma_custom DROP CONSTRAINT IF EXISTS core_oghma_custom_version_priority_check, '
            . implode(', ', array_map(static fn (string $column): string => "DROP COLUMN {$column}", self::OGHMA_COLUMNS))
        );
    }

    /**
     * Re-adds the columns. dialogue_text is refilled from request_payload and Oghma values from the archive when it exists.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_profiles ADD COLUMN IF NOT EXISTS default_npc TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS default_narrator TEXT DEFAULT NULL'
        );
        $this->addSql(
            'ALTER TABLE public.core_server ADD COLUMN IF NOT EXISTS last_client_connected TIMESTAMP(0) WITHOUT TIME ZONE DEFAULT NULL'
        );

        $hasText = $this->connection->fetchOne(
            "SELECT 1 FROM information_schema.columns WHERE table_schema = 'public' "
            . "AND table_name = 'core_dialogue_request' AND column_name = 'dialogue_text'"
        ) !== false;
        if (!$hasText) {
            $this->addSql("ALTER TABLE public.core_dialogue_request ADD COLUMN dialogue_text TEXT NOT NULL DEFAULT ''");
            $this->addSql("UPDATE public.core_dialogue_request SET dialogue_text = COALESCE(request_payload->'dialogue'->>'text', '')");
        }

        $this->addSql(
            'ALTER TABLE public.core_oghma_custom '
            . 'ADD COLUMN IF NOT EXISTS known_by_races TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS known_by_factions TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS always_include BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'ADD COLUMN IF NOT EXISTS version_key TEXT DEFAULT NULL, '
            . 'ADD COLUMN IF NOT EXISTS version_priority INTEGER NOT NULL DEFAULT 0'
        );
        $this->addSql('ALTER TABLE public.core_oghma_custom DROP CONSTRAINT IF EXISTS core_oghma_custom_version_priority_check');
        $this->addSql(
            'ALTER TABLE public.core_oghma_custom ADD CONSTRAINT core_oghma_custom_version_priority_check '
            . 'CHECK (version_priority BETWEEN -1000 AND 1000)'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_custom_always_idx ON public.core_oghma_custom (version_priority) WHERE always_include'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_oghma_custom_version_key_idx '
            . 'ON public.core_oghma_custom (version_key) WHERE version_key IS NOT NULL'
        );

        $archive = self::ARCHIVE . '.core_oghma_custom_columns';
        if ($this->connection->fetchOne('SELECT to_regclass(:name)', ['name' => $archive]) !== null) {
            // The archive stays; it is only copied back.
            $this->addSql(
                'UPDATE public.core_oghma_custom c SET '
                . implode(', ', array_map(static fn (string $column): string => "{$column} = a.{$column}", self::OGHMA_COLUMNS))
                . " FROM {$archive} a WHERE a.topic = c.topic"
            );
        }
    }
}

<?php

/**
 * Renames the installation table server to core_server, keeping everything else as it is.
 *
 * A table rename keeps the table's OID, so its rows, the id sequence
 * (server_id_seq, still owned by the id column), the sequence's next value,
 * the server_pkey constraint and index and every grant stay unchanged. Their
 * own names are deliberately left alone. The edit API keeps the entity name
 * "server".
 *
 * Run it with Apache, the workers and notify-server stopped. A build from
 * before this migration only knows the name "server", so a rollback runs
 * down() first and then starts the older build.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261115090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Rename the installation table server to core_server';
    }

    /**
     * Gives the installation table the core_ name of the mapped entities.
     */
    public function up(Schema $schema): void
    {
        $this->rename('server', 'core_server');
    }

    /**
     * Restores the old name, for a rollback to a build from before this migration.
     */
    public function down(Schema $schema): void
    {
        $this->rename('core_server', 'server');
    }

    /**
     * Checks the table and the free name, locks the table and queues the rename.
     *
     * Every refusal leaves the database unchanged. Views and keys refer to the
     * table by OID and follow the rename; a function body that names the table
     * in its text would not, so one is refused for review.
     */
    private function rename(string $from, string $to): void
    {
        $this->abortIf(
            !$this->connection->isTransactionActive(),
            static::class . ' must run inside the migration transaction; it was left unchanged.'
        );
        $kind = $this->connection->fetchOne(
            "SELECT relkind FROM pg_class WHERE relnamespace = 'public'::regnamespace AND relname = :name",
            ['name' => $from]
        );
        $this->abortIf($kind !== 'r', "public.{$from} is not an existing ordinary table; it was left unchanged.");
        $taken = $this->connection->fetchOne(
            "SELECT 1 FROM pg_class WHERE relnamespace = 'public'::regnamespace AND relname = :name "
            . "UNION ALL SELECT 1 FROM pg_type WHERE typnamespace = 'public'::regnamespace AND typname = :name LIMIT 1",
            ['name' => $to]
        );
        $this->abortIf(
            $taken !== false,
            "public already holds an object named {$to}; rename or remove it first; public.{$from} was left unchanged."
        );
        $inherited = $this->connection->fetchOne(
            'SELECT 1 FROM pg_inherits WHERE inhrelid = CAST(:table AS regclass) OR inhparent = CAST(:table AS regclass) LIMIT 1',
            ['table' => "public.{$from}"]
        );
        $this->abortIf($inherited !== false, "public.{$from} takes part in inheritance or partitioning; it was left unchanged.");
        $functions = $this->connection->fetchFirstColumn(
            "SELECT p.oid::regprocedure::text FROM pg_proc p WHERE p.pronamespace = 'public'::regnamespace "
            . "AND p.prosrc ~ ('\\m' || :name || '\\M') AND NOT EXISTS (SELECT 1 FROM pg_depend d "
            . "WHERE d.classid = 'pg_proc'::regclass AND d.objid = p.oid AND d.deptype = 'e') ORDER BY 1",
            ['name' => $from]
        );
        $this->abortIf(
            $functions !== [],
            'Functions name public.' . $from . ' in their text (' . implode(', ', $functions) . ') and would break; '
            . 'update or drop them first; it was left unchanged.'
        );

        $this->connection->executeStatement("LOCK TABLE public.{$from} IN ACCESS EXCLUSIVE MODE");
        $this->addSql("ALTER TABLE public.{$from} RENAME TO {$to}");
    }
}

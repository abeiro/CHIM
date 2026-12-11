<?php

/**
 * Lets a memory be forgotten and edited from the Memories page without the workers bringing it back.
 *
 * core_memory.status is 'active' or 'forgotten'. A forgotten memory is never
 * recalled, summarized into a middle-term digest, embedded or counted, but its
 * row stays: the memory-context worker continues after the newest stored
 * window and memory-sources copies only entries without a row, so keeping the
 * row is what stops a forgotten memory from being written again.
 *
 * core_memory.revision counts edits, so a page can refuse to overwrite a
 * memory someone else changed meanwhile.
 *
 * Existing rows become active at revision 0. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261204090500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_memory status (active or forgotten) and revision';
    }

    /**
     * Adds the two columns, the status check and an index of forgotten rows.
     */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_memory ADD COLUMN IF NOT EXISTS status TEXT NOT NULL DEFAULT 'active'");
        $this->addSql('ALTER TABLE core_memory ADD COLUMN IF NOT EXISTS revision INTEGER NOT NULL DEFAULT 0');
        $this->addSql(<<<'SQL'
            DO $do$
            BEGIN
                IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = 'core_memory_status'
                    AND conrelid = format('%I.core_memory', current_schema())::regclass) THEN
                    EXECUTE format('ALTER TABLE %I.core_memory ADD CONSTRAINT core_memory_status '
                        || 'CHECK (status IN (''active'', ''forgotten''))', current_schema());
                END IF;
            END
            $do$
            SQL);
        $this->addSql(
            "CREATE INDEX IF NOT EXISTS core_memory_forgotten ON core_memory (playthrough_id, gamets DESC) WHERE status = 'forgotten'"
        );
    }

    /**
     * Removes the columns; forgotten memories become ordinary memories again.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP INDEX IF EXISTS core_memory_forgotten');
        $this->addSql('ALTER TABLE core_memory DROP CONSTRAINT IF EXISTS core_memory_status');
        $this->addSql('ALTER TABLE core_memory DROP COLUMN IF EXISTS revision');
        $this->addSql('ALTER TABLE core_memory DROP COLUMN IF EXISTS status');
    }
}

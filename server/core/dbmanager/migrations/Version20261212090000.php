<?php

/**
 * Lets core_memory hold the marker of a context window that had no dialogue.
 *
 * The memory-context worker continues after the newest stored window, so a
 * window it chose not to summarize (only actions, no spoken line) still needs
 * a row, or it would be offered again on every run. That row has status
 * 'skipped' and no text: it is never recalled, embedded, edited or shown as a
 * memory, and loading an earlier save deletes it like any other memory.
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261212090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Allow core_memory status 'skipped' for context windows without dialogue";
    }

    /**
     * Replaces the status check with one that also accepts 'skipped'.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_memory DROP CONSTRAINT IF EXISTS core_memory_status');
        $this->addSql("ALTER TABLE core_memory ADD CONSTRAINT core_memory_status CHECK (status IN ('active', 'forgotten', 'skipped'))");
    }

    /**
     * Removes the markers and restores the previous check; their windows are summarized again on the next run.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_memory WHERE status = 'skipped'");
        $this->addSql('ALTER TABLE core_memory DROP CONSTRAINT IF EXISTS core_memory_status');
        $this->addSql("ALTER TABLE core_memory ADD CONSTRAINT core_memory_status CHECK (status IN ('active', 'forgotten'))");
    }
}

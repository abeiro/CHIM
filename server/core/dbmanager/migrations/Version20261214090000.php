<?php

/**
 * Records which extension added a memory (extension API 1.8.1), so memories of a disabled extension stay out of recall.
 *
 * core_memory.extension_id is null for core's own memories. Memories that
 * core()->memories()->add() stored before this column existed have
 * source_type 'extension' and a source_key that starts with "<extension id>:",
 * so they get their owner from it. The rows are never deleted when an
 * extension is switched off; recall only skips them until it is enabled again.
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261214090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_memory.extension_id, the extension that added a memory';
    }

    /**
     * Adds the column and fills it for memories extensions added before it existed.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_memory ADD COLUMN IF NOT EXISTS extension_id TEXT DEFAULT NULL');
        $this->addSql("UPDATE core_memory SET extension_id = split_part(source_key, ':', 1) "
            . "WHERE source_type = 'extension' AND extension_id IS NULL AND position(':' IN source_key) > 1");
    }

    /**
     * Drops the column; every memory is then recalled whatever state its extension is in, as before.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_memory DROP COLUMN IF EXISTS extension_id');
    }
}

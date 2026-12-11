<?php

/**
 * Records where authored library rows came from, so every library page can show and filter one Source.
 *
 * The library pages name a row's source the same way: Stock (shipped with the
 * install), Custom (stored from an uploaded file) or Manual (typed in a form).
 * Stock rows live in their own tables; this marks the authored rows:
 * - core_item_description_custom.origin and core_npc_biography_template.origin:
 *   manual or import. Rows stored before this are marked manual, as their
 *   origin was never kept.
 * - core_oghma_custom.source also allows import, beside manual and legacy (a
 *   converted legacy file, which is uploaded too and shows as Custom).
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261201170000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record whether authored descriptions, biography templates and Oghma entries were typed or imported';
    }

    /**
     * Adds the origin columns and widens the Oghma source check.
     */
    public function up(Schema $schema): void
    {
        foreach (['core_item_description_custom', 'core_npc_biography_template'] as $table) {
            $this->addSql("ALTER TABLE {$table} ADD COLUMN IF NOT EXISTS origin TEXT NOT NULL DEFAULT 'manual'");
            $this->addSql(
                "ALTER TABLE {$table} DROP CONSTRAINT IF EXISTS {$table}_origin_check, "
                . "ADD CONSTRAINT {$table}_origin_check CHECK (origin IN ('manual', 'import'))"
            );
        }
        $this->addSql(
            'ALTER TABLE core_oghma_custom DROP CONSTRAINT IF EXISTS core_oghma_custom_source_check, '
            . "ADD CONSTRAINT core_oghma_custom_source_check CHECK (source IN ('manual', 'import', 'legacy'))"
        );
    }

    /**
     * Removes the origin columns; imported Oghma entries go back to manual so the earlier check holds.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("UPDATE core_oghma_custom SET source = 'manual' WHERE source = 'import'");
        $this->addSql(
            'ALTER TABLE core_oghma_custom DROP CONSTRAINT IF EXISTS core_oghma_custom_source_check, '
            . "ADD CONSTRAINT core_oghma_custom_source_check CHECK (source IN ('manual', 'legacy'))"
        );
        foreach (['core_item_description_custom', 'core_npc_biography_template'] as $table) {
            $this->addSql("ALTER TABLE {$table} DROP CONSTRAINT IF EXISTS {$table}_origin_check");
            $this->addSql("ALTER TABLE {$table} DROP COLUMN IF EXISTS origin");
        }
    }
}

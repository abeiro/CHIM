<?php

/** Keep optional item selection tags beside the authored name and description. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231190200 extends AbstractMigration
{
    /** Existing rows retain their original text and have no tags. */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_item_description_custom ADD COLUMN IF NOT EXISTS tags TEXT NOT NULL DEFAULT ''");
    }

    /** Do not discard tags authored after the upgrade. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Preserve authored item tags.');
    }
}

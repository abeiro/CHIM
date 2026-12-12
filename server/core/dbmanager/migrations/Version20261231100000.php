<?php

/** Adds opt-in narrator preferences without changing saved dialogue. */

declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231100000 extends AbstractMigration
{
    /** Identify this migration in installation reports. */
    public function getDescription(): string
    {
        return 'Store optional narrator conversation and shared behaviour settings per playthrough';
    }

    /** Empty preferences keep existing playthroughs opted out. */
    public function up(Schema $schema): void
    {
        $this->addSql("ALTER TABLE core_playthrough ADD COLUMN narrator_preferences JSONB NOT NULL DEFAULT '{}'::jsonb");
    }

    /** Roll back only the preferences column. */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_playthrough DROP COLUMN narrator_preferences');
    }
}

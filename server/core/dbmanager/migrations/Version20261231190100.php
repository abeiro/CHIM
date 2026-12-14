<?php

/** Cache only game-resolved metadata for the current creator scan. Descriptions stay in their original tables. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231190100 extends AbstractMigration
{
    /** One replaceable snapshot. A server restart can safely invalidate it. */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE UNLOGGED TABLE core_creator_item_scan (
            singleton BOOLEAN PRIMARY KEY DEFAULT TRUE CHECK (singleton),
            session_id UUID NOT NULL, scan_id UUID NOT NULL, items JSONB NOT NULL
        )');
    }

    /** No character data is stored in this cache. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_creator_item_scan');
    }
}

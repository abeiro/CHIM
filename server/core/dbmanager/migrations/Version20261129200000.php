<?php

/**
 * Creates core_bgl_merchant: the merchants Background Life NPCs know of, where they are and what they sold when last read.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261129200000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_bgl_merchant, the catalog of merchants Background Life NPCs can travel to and trade with';
    }

    /**
     * Creates the table, one row per merchant reference and playthrough.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS core_bgl_merchant ('
            . 'id BIGSERIAL PRIMARY KEY, playthrough_id UUID NOT NULL, plugin TEXT NOT NULL, refid TEXT NOT NULL, name TEXT NOT NULL, '
            . 'character_id INT NULL, location_id BIGINT NULL, faction_name TEXT NULL, hours_start INT NULL, hours_end INT NULL, '
            . 'buys_stolen BOOLEAN NOT NULL DEFAULT FALSE, buys_non_stolen BOOLEAN NOT NULL DEFAULT TRUE, '
            . 'goods JSONB NULL, gold INT NULL, goods_gamets BIGINT NULL, listed_at TIMESTAMP(6) WITH TIME ZONE NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_bgl_merchant_ref UNIQUE (playthrough_id, plugin, refid))');
    }

    /**
     * Drops the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_bgl_merchant');
    }
}

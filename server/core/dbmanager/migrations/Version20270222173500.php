<?php

/**
 * Creates core_bgl_item_price: the value the game last read for each item, by plugin and base id, per playthrough.
 *
 * Background Life fills it from every merchant and NPC inventory it reads, and uses it to price goods that a merchant
 * row stored by name only. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270222173500 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_bgl_item_price, the Background Life price cache of items by plugin and base id';
    }

    /**
     * Creates the table, one row per item and playthrough, and the index of its name lookups.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE IF NOT EXISTS core_bgl_item_price ('
            . 'playthrough_id UUID NOT NULL, plugin TEXT NOT NULL, baseid TEXT NOT NULL, name TEXT NOT NULL, value INT NOT NULL, '
            . 'gamets BIGINT NOT NULL, updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'CONSTRAINT core_bgl_item_price_pkey PRIMARY KEY (playthrough_id, plugin, baseid))');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_bgl_item_price_name ON core_bgl_item_price (playthrough_id, LOWER(name))');
    }

    /**
     * Drops the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_bgl_item_price');
    }
}

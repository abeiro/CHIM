<?php

/**
 * Adds the in-game timestamps to persisted dialogue requests.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261028074500 extends AbstractMigration
{
    /**
     * Adds the required game-time columns.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_dialogue_request '
            . 'ADD COLUMN gamets BIGINT NOT NULL, '
            . 'ADD COLUMN gametm BIGINT NOT NULL'
        );
    }

    /**
     * Removes the game-time columns.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE public.core_dialogue_request '
            . 'DROP COLUMN gamets, DROP COLUMN gametm'
        );
    }
}

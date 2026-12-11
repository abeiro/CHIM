<?php

/** Tracks native courier acknowledgments separately from the generated letter. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128071000 extends AbstractMigration
{
    public function getDescription(): string
    {
        return 'Store witnessed Background Life courier receipts';
    }

    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_bgl_letter ADD CONSTRAINT core_bgl_letter_courier_scope UNIQUE (id, playthrough_id)');
        $this->addSql(
            'CREATE TABLE core_bgl_letter_courier_receipt ('
            . 'letter_id BIGINT NOT NULL, '
            . 'playthrough_id UUID NOT NULL, session_id UUID NOT NULL, '
            . 'gamets BIGINT NOT NULL CHECK (gamets >= 0), '
            . "state TEXT NOT NULL CHECK (state IN ('queued', 'delivered')), "
            . 'FOREIGN KEY (letter_id, playthrough_id) REFERENCES core_bgl_letter (id, playthrough_id) ON DELETE CASCADE, '
            . 'PRIMARY KEY (letter_id, state))'
        );
        $this->addSql(
            'CREATE INDEX core_bgl_letter_courier_receipt_rewind_idx ON core_bgl_letter_courier_receipt (playthrough_id, gamets)'
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_bgl_letter_courier_receipt');
        $this->addSql('ALTER TABLE core_bgl_letter DROP CONSTRAINT core_bgl_letter_courier_scope');
    }
}

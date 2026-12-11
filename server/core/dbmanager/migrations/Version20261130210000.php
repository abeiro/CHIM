<?php

/**
 * Lets the player write to Background Life NPCs: a letter can answer another, carries the courier fee, and
 * its courier receipts follow a player letter from the courier's request to the NPC receiving it.
 *
 * A receipt keeps when it was written in real time too, so the server can give up on a courier that never
 * arrives. The new states are requested, collected and received (a letter from the player), read (the player
 * read a letter from an NPC) and discussed (the letter came up in a conversation face to face).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261130210000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Two-way Background Life letters: replies, courier fee and the receipts of player letters';
    }

    /**
     * Adds the letter columns and widens the receipt states; running it on a schema that has the columns changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_bgl_letter ADD COLUMN IF NOT EXISTS in_reply_to BIGINT NULL');
        $this->addSql('ALTER TABLE core_bgl_letter ADD COLUMN IF NOT EXISTS fee INT NOT NULL DEFAULT 0');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_bgl_letter_people_idx ON core_bgl_letter '
            . '(playthrough_id, recipient_character_id, author_character_id)');
        $this->addSql('ALTER TABLE core_bgl_letter_courier_receipt DROP CONSTRAINT IF EXISTS core_bgl_letter_courier_receipt_state_check');
        $this->addSql('ALTER TABLE core_bgl_letter_courier_receipt ADD CONSTRAINT core_bgl_letter_courier_receipt_state_check '
            . "CHECK (state IN ('queued', 'delivered', 'requested', 'collected', 'received', 'read', 'discussed'))");
        $this->addSql('ALTER TABLE core_bgl_letter_courier_receipt ADD COLUMN IF NOT EXISTS '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP');
    }

    /**
     * Removes the new receipts and columns; the letters the player wrote stay as plain stored letters.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM core_bgl_letter_courier_receipt WHERE state NOT IN ('queued', 'delivered')");
        $this->addSql('ALTER TABLE core_bgl_letter_courier_receipt DROP COLUMN IF EXISTS created_at');
        $this->addSql('ALTER TABLE core_bgl_letter_courier_receipt DROP CONSTRAINT IF EXISTS core_bgl_letter_courier_receipt_state_check');
        $this->addSql('ALTER TABLE core_bgl_letter_courier_receipt ADD CONSTRAINT core_bgl_letter_courier_receipt_state_check '
            . "CHECK (state IN ('queued', 'delivered'))");
        $this->addSql('DROP INDEX IF EXISTS core_bgl_letter_people_idx');
        $this->addSql('ALTER TABLE core_bgl_letter DROP COLUMN IF EXISTS fee');
        $this->addSql('ALTER TABLE core_bgl_letter DROP COLUMN IF EXISTS in_reply_to');
    }
}

<?php

/**
 * Adds core_action_offer_capture, the identity of one final action offer.
 *
 * This is not the Interact migration Version20261128050000. The row hangs off
 * the dialogue request and the playthrough, so those existing deletes remove
 * it. The document stores action ids, owners and selector modes only.
 * Running this again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128060000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_action_offer_capture for one final action-offer identity';
    }

    /**
     * Creates the capture table. A second run finds it already there and does nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_action_offer_capture ('
            . 'id BIGSERIAL NOT NULL, '
            . 'request_id TEXT NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'owner_rid TEXT NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'surface TEXT NOT NULL, '
            . 'offers JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_action_offer_capture_request_fk FOREIGN KEY (request_id) '
            . 'REFERENCES core_dialogue_request (request_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_action_offer_capture_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_action_offer_capture_actor UNIQUE (request_id, character_id, surface), '
            . "CONSTRAINT core_action_offer_capture_surface CHECK (surface IN ("
            . "'dialogue_single', 'dialogue_two_step', 'director_single', 'director_multi', 'rechat')), "
            . "CONSTRAINT core_action_offer_capture_owner CHECK (owner_rid ~ '^[0-9A-F]{8}$'), "
            . 'CONSTRAINT core_action_offer_capture_character CHECK (character_id BETWEEN 1 AND 2147483647), '
            . 'CONSTRAINT core_action_offer_capture_offers CHECK ('
            . "jsonb_typeof(offers) = 'object' "
            . 'AND char_length(offers::text) <= 8192 '
            . "AND jsonb_typeof(offers -> 'actions') = 'array' "
            . "AND jsonb_typeof(offers -> 'modes') = 'array')"
            . ')'
        );
    }

    /**
     * Drops the capture table. Dialogue requests and playthroughs are left as they are.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_action_offer_capture');
    }
}

<?php

/**
 * Records each published come_closer on the playthrough timeline.
 *
 * The row is written when the dialogue.action is published, at the line's
 * gamets, for that playthrough and character. A receipt does not write one.
 * Saves and loads delete rows after the restored point, the same cut
 * core_context_event uses, so a discarded future cannot hold the actor again
 * once game time passes it. Deleting the playthrough or the NPC removes its rows.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127190000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Record published come_closer issues on the playthrough timeline';
    }

    /**
     * Creates the issued-action table. Running it again changes nothing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_come_closer_issued ('
            . 'issue_id BIGSERIAL NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'character_id INTEGER NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'CONSTRAINT core_come_closer_issued_pkey PRIMARY KEY (issue_id), '
            . 'CONSTRAINT core_come_closer_issued_character CHECK (character_id >= 1), '
            . 'CONSTRAINT core_come_closer_issued_gamets CHECK (gamets >= 0), '
            . 'CONSTRAINT core_come_closer_issued_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE, '
            . 'CONSTRAINT core_come_closer_issued_character_fk FOREIGN KEY (character_id) '
            . 'REFERENCES core_npc (character_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_come_closer_issued_actor_idx '
            . 'ON core_come_closer_issued (playthrough_id, character_id, gamets DESC)'
        );
    }

    /**
     * Removes the issued-action table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_come_closer_issued');
    }
}

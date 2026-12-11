<?php

/** Adds current relationship load qualification and short-lived delivered segment proofs. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261108231000 extends AbstractMigration
{
    /** Legacy save and memory tables are independent of both new relationship tables. */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE core_relationship_session ('
            . 'singleton BOOLEAN PRIMARY KEY DEFAULT TRUE CHECK (singleton), '
            . 'playthrough_id UUID NOT NULL REFERENCES core_playthrough(playthrough_id) ON DELETE CASCADE, '
            . 'session_id UUID NOT NULL, grant_id UUID NOT NULL UNIQUE, loaded_token UUID)'
        );
        $this->addSql(
            'CREATE TABLE core_relationship_output_proof ('
            . 'grant_id UUID NOT NULL REFERENCES core_relationship_session(grant_id) ON DELETE CASCADE, '
            . 'message_id BIGINT NOT NULL CHECK (message_id > 0), exchange_id UUID NOT NULL, '
            . 'event_id BIGINT NOT NULL CHECK (event_id > 0), '
            . "speaker_side TEXT NOT NULL CHECK (speaker_side IN ('source', 'target')), "
            . 'text_sha256 CHAR(64) NOT NULL, '
            . 'origin JSONB NOT NULL, PRIMARY KEY (grant_id, message_id))'
        );
        $this->addSql('CREATE INDEX core_relationship_output_exchange_idx ON core_relationship_output_proof (grant_id, exchange_id)');
    }

    /** Drops transient load qualification. Retained save checkpoints are in a separate migration. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_relationship_output_proof');
        $this->addSql('DROP TABLE core_relationship_session');
    }
}

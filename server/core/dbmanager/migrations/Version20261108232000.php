<?php

/** Stores acknowledged work and the current applied and offered relationship tokens. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261108232000 extends AbstractMigration
{
    /** Adds only relationship-owned transient state. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_relationship_session ADD applied_token UUID, ADD offered_token UUID, ADD offered_exchange UUID, ADD offered_exposed BOOLEAN NOT NULL DEFAULT FALSE');
        $this->addSql('UPDATE core_relationship_session SET applied_token = loaded_token');
        $this->addSql('ALTER TABLE core_relationship_output_proof ADD created_at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp()');
        $this->addSql(
            'CREATE TABLE core_relationship_batch ('
            . 'grant_id UUID NOT NULL REFERENCES core_relationship_session(grant_id) ON DELETE CASCADE, '
            . 'exchange_id UUID NOT NULL, admitted_at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp(), '
            . 'ready_at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp(), '
            . 'attempts SMALLINT NOT NULL DEFAULT 0 CHECK (attempts BETWEEN 0 AND 3), '
            . 'claim_id UUID, claim_until TIMESTAMPTZ, offered_author_revision BIGINT, PRIMARY KEY (grant_id, exchange_id))'
        );
    }

    /** Removes transient work only. Issued checkpoints remain available. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_relationship_batch');
        $this->addSql('ALTER TABLE core_relationship_output_proof DROP created_at');
        $this->addSql('ALTER TABLE core_relationship_session DROP applied_token, DROP offered_token, DROP offered_exchange, DROP offered_exposed');
    }
}

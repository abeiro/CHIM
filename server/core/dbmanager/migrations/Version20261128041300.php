<?php

/** Adds bounded retrieval audit storage for correlated NPC dialogue. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128041300 extends AbstractMigration
{
    public function getDescription(): string
    {
        return 'Adds bounded Oghma retrieval audit history.';
    }

    // The slot constraint bounds the table even with concurrent writers.
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE SEQUENCE IF NOT EXISTS core_oghma_audit_id_seq AS bigint');
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_audit (
                slot smallint PRIMARY KEY CHECK (slot BETWEEN 0 AND 999),
                id bigint NOT NULL UNIQUE,
                request_id uuid NOT NULL,
                created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
                status varchar(20) NOT NULL,
                routing_outcome varchar(20) NOT NULL,
                topics jsonb NOT NULL CHECK (jsonb_typeof(topics) = \'array\' AND jsonb_array_length(topics) <= 200)
            )'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_oghma_audit_request_idx ON core_oghma_audit (request_id, id DESC)');
    }

    // Removes only this audit history and its sequence.
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_oghma_audit');
        $this->addSql('DROP SEQUENCE IF EXISTS core_oghma_audit_id_seq');
    }
}

<?php

/**
 * Creates the persisted dialogue request table.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261028071000 extends AbstractMigration
{
    /**
     * Creates the dialogue request schema and its lookup indexes.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_dialogue_request ('
            . 'id BIGSERIAL NOT NULL, '
            . 'request_id TEXT NOT NULL UNIQUE, '
            . 'request_created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'request_type TEXT NOT NULL, '
            . 'chain_id TEXT NOT NULL, '
            . 'speaker_rid TEXT NOT NULL, '
            . 'listener_rid TEXT DEFAULT NULL, '
            . 'dialogue_text TEXT NOT NULL, '
            . 'input_mode TEXT DEFAULT NULL, '
            . 'request_payload JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'completed_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'cancelled_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'status TEXT NOT NULL DEFAULT \'pending\', '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_dialogue_request_status_check CHECK ('
            . 'status IN (\'pending\', \'completed\', \'cancelled\')), '
            . 'CONSTRAINT core_dialogue_request_payload_check CHECK ('
            . 'jsonb_typeof(request_payload) = \'object\')'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX core_dialogue_request_chain_idx '
            . 'ON public.core_dialogue_request (chain_id, created_at)'
        );
    }

    /**
     * Removes the dialogue request schema.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_dialogue_request');
    }
}

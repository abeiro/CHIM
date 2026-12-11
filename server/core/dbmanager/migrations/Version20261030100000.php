<?php

/**
 * Adds core_llm_request_log, which keeps every request sent to an LLM, its result and its usage.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261030100000 extends AbstractMigration
{
    /**
     * Creates the LLM request log table.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_llm_request_log ('
            . 'id BIGSERIAL NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'finished_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'duration_ms INTEGER DEFAULT NULL, '
            . "status TEXT NOT NULL DEFAULT 'running', "
            . 'purpose TEXT DEFAULT NULL, correlation_id TEXT DEFAULT NULL, replay_of_id BIGINT DEFAULT NULL, '
            . 'connector_id INTEGER DEFAULT NULL, driver TEXT NOT NULL, model TEXT NOT NULL, '
            . 'connector_settings JSONB NOT NULL, request JSONB NOT NULL, request_body JSONB DEFAULT NULL, '
            . 'http_status INTEGER DEFAULT NULL, response_content TEXT DEFAULT NULL, '
            . 'response_data JSONB DEFAULT NULL, response_envelope JSONB DEFAULT NULL, '
            . 'finish_reason TEXT DEFAULT NULL, usage JSONB DEFAULT NULL, '
            . 'prompt_tokens INTEGER DEFAULT NULL, completion_tokens INTEGER DEFAULT NULL, '
            . 'total_tokens INTEGER DEFAULT NULL, cost DOUBLE PRECISION DEFAULT NULL, '
            . 'error_class TEXT DEFAULT NULL, error_message TEXT DEFAULT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_llm_request_log_replay_fk FOREIGN KEY (replay_of_id) '
            . 'REFERENCES public.core_llm_request_log (id) ON DELETE SET NULL'
            . ')'
        );
        $this->addSql('CREATE INDEX core_llm_request_log_created_idx ON public.core_llm_request_log (created_at)');
        $this->addSql('CREATE INDEX core_llm_request_log_correlation_idx ON public.core_llm_request_log (correlation_id)');
        $this->addSql('CREATE INDEX core_llm_request_log_replay_idx ON public.core_llm_request_log (replay_of_id)');
    }

    /**
     * Drops the LLM request log table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_llm_request_log');
    }
}

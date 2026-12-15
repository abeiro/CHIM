<?php

/**
 * Adds core_media_request_log, the record of every speech (TTS), transcription (STT) and vision call.
 *
 * Each row keeps the text sent and the text that came back, beside the LLM
 * request log. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270117090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the speech, transcription and vision request log';
    }

    /**
     * Creates the table and its indexes when they are missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS public.core_media_request_log ('
            . 'id BIGSERIAL NOT NULL PRIMARY KEY, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'duration_ms INTEGER NOT NULL, '
            . 'kind TEXT NOT NULL, status TEXT NOT NULL, correlation_id TEXT DEFAULT NULL, '
            . 'connector_id INTEGER DEFAULT NULL, driver TEXT NOT NULL, model TEXT NOT NULL, '
            . 'input_text TEXT DEFAULT NULL, output_text TEXT DEFAULT NULL, '
            . 'details JSONB NOT NULL, error_message TEXT DEFAULT NULL)'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_media_request_log_created_idx ON public.core_media_request_log (created_at)');
        $this->addSql('CREATE INDEX IF NOT EXISTS core_media_request_log_correlation_idx ON public.core_media_request_log (correlation_id)');
    }

    /**
     * Drops the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS public.core_media_request_log');
    }
}

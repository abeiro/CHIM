<?php

/**
 * Adds core_reply_rating, which keeps the player's score and remarks for a reply stored in the LLM request log.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261120174200 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_reply_rating for the ratings of stored NPC replies';
    }

    /**
     * Creates the rating table; running it again changes nothing.
     *
     * A rating belongs to one log row and is removed with it. Prompt and reply
     * text stay in the log and are never copied here.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_reply_rating ('
            . 'log_id BIGINT NOT NULL, '
            . 'rating SMALLINT NOT NULL, '
            . "tags JSONB NOT NULL DEFAULT '[]', "
            . "note TEXT NOT NULL DEFAULT '', "
            . "expected_reply TEXT NOT NULL DEFAULT '', "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (log_id), '
            . 'CONSTRAINT core_reply_rating_range CHECK (rating BETWEEN 1 AND 5), '
            . 'CONSTRAINT core_reply_rating_log_fk FOREIGN KEY (log_id) '
            . 'REFERENCES core_llm_request_log (id) ON DELETE CASCADE'
            . ')'
        );
    }

    /**
     * Drops the rating table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_reply_rating');
    }
}

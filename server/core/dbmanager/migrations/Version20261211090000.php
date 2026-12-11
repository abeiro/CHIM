<?php

/**
 * Adds core_extension_event_tag: the tags extensions put on core context events (extension API 1.7).
 *
 * core()->tagEvent() writes a row here and core()->events()->tags() reads the
 * extension's own rows back. Core's own event rows never change. A tag goes
 * with its event: deleting the event, by a playthrough delete or a timeline
 * cut, deletes its tags. Playthrough copies give events new ids and do not
 * copy the tags.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261211090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add extension event tags';
    }

    /**
     * Creates core_extension_event_tag with its event index.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_extension_event_tag ('
            . 'extension_id TEXT NOT NULL, '
            . 'event_id BIGINT NOT NULL, '
            . 'tag TEXT NOT NULL CHECK (char_length(tag) BETWEEN 1 AND 100), '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (extension_id, event_id, tag), '
            . 'CONSTRAINT core_extension_event_tag_event_fk FOREIGN KEY (event_id) '
            . 'REFERENCES core_context_event (id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_extension_event_tag_event ON core_extension_event_tag (event_id)');
    }

    /**
     * Drops core_extension_event_tag.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_extension_event_tag');
    }
}

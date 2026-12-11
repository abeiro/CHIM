<?php

/** Adds the retained relationship checkpoint pointer of each playthrough and the negotiated result of each grant. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261125090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_playthrough.relationship_retained_token and the retention result of core_relationship_session';
    }

    /**
     * Adds nullable columns only; every existing load keeps its behaviour.
     *
     * The pointer is seeded only from the applied token of the current native
     * session when that token is a stored checkpoint of the same playthrough,
     * never from an offered token.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_playthrough ADD COLUMN IF NOT EXISTS relationship_retained_token UUID DEFAULT NULL');
        $this->addSql(
            'ALTER TABLE core_relationship_session ADD retention_requested BOOLEAN NOT NULL DEFAULT FALSE, ADD retained_token UUID DEFAULT NULL'
        );
        $this->addSql(
            'UPDATE core_playthrough p SET relationship_retained_token = s.applied_token '
            . 'FROM core_relationship_session s JOIN core_relationship_checkpoint c '
            . 'ON c.token = s.applied_token AND c.playthrough_id = s.playthrough_id AND c.version = 1 '
            . 'WHERE p.playthrough_id = s.playthrough_id AND p.relationship_retained_token IS NULL'
        );
    }

    /** Drops the pointer and the negotiated grant result; the immutable checkpoints stay. */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_relationship_session DROP retention_requested, DROP retained_token');
        $this->addSql('ALTER TABLE core_playthrough DROP relationship_retained_token');
    }
}

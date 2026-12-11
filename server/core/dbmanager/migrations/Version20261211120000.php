<?php

/**
 * Adds core_extension_actor_state: the short public facts the game sets about actors with CHIM_API.SetActorState.
 *
 * One row is one fact (key <extension id>.<name>) about one actor, by its
 * runtime id, in one load session, until it expires. A later session never
 * reads it; rows are removed with their playthrough.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261211120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add extension actor state facts';
    }

    /**
     * Creates core_extension_actor_state with its playthrough index.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_extension_actor_state ('
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'rid TEXT NOT NULL, '
            . 'state_key TEXT NOT NULL, '
            . 'text TEXT NOT NULL, '
            . 'expires_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (session_id, rid, state_key)'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_extension_actor_state_playthrough ON core_extension_actor_state (playthrough_id)');
    }

    /**
     * Drops the table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_extension_actor_state');
    }
}

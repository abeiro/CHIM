<?php

/**
 * Adds core_plugin_actor_fact: the actor facts a plugin sets "until cleared" (CHIM_API.SetActorState with ttl 0).
 *
 * Timed facts stay in core_plugin_actor_state, scoped to one load session. A fact set until cleared belongs to the
 * playthrough instead, so it is still there after the next game load, until the plugin clears it. Deleting the
 * playthrough deletes its facts.
 *
 * Additive and guarded: a fresh install and an upgrade end the same, and running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270114090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add core_plugin_actor_fact, plugin actor facts kept until cleared';
    }

    /**
     * Creates the facts table when missing.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_plugin_actor_fact ('
            . 'playthrough_id UUID NOT NULL, '
            . 'rid TEXT NOT NULL, '
            . 'state_key TEXT NOT NULL, '
            . 'text TEXT NOT NULL, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'CONSTRAINT core_plugin_actor_fact_pkey PRIMARY KEY (playthrough_id, rid, state_key), '
            . 'CONSTRAINT core_plugin_actor_fact_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
    }

    /**
     * Drops the facts table; plugins set their facts again on the next load.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_plugin_actor_fact');
    }
}

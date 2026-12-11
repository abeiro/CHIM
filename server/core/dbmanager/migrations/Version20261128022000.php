<?php

/**
 * Adds core_director_scene_plan, the checked multi-actor Director scene for one load (api/v1/dialogue/PLAN.md).
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128022000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_director_scene_plan for a versioned Director scene plan';
    }

    /**
     * Creates the plan table. Running it again changes nothing.
     *
     * One row is one chain on one load. The document is the checked plan,
     * bounded so it cannot grow into a transcript or a command script. A load
     * deletes every row, and deleting a playthrough deletes its rows.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_director_scene_plan ('
            . 'id BIGSERIAL NOT NULL, '
            . 'plan_id UUID NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'session_id UUID NOT NULL, '
            . 'request_id UUID NOT NULL, '
            . 'schema_version SMALLINT NOT NULL, '
            . 'status TEXT NOT NULL, '
            . 'document JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_director_scene_plan_key UNIQUE (playthrough_id, session_id, plan_id), '
            . 'CONSTRAINT core_director_scene_plan_request_key UNIQUE (request_id), '
            . 'CONSTRAINT core_director_scene_plan_version CHECK (schema_version = 1), '
            . "CONSTRAINT core_director_scene_plan_status CHECK (status IN ('pending', 'published', 'cancelled', 'superseded')), "
            // The document holds the admitted roster, the generated plan, and completion records.
            . 'CONSTRAINT core_director_scene_plan_document CHECK (octet_length(document::text) BETWEEN 2 AND 32768), '
            . 'CONSTRAINT core_director_scene_plan_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE'
            . ')'
        );
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_director_scene_plan_load_idx '
            . 'ON core_director_scene_plan (playthrough_id, session_id, status)'
        );
    }

    /**
     * Drops the plan table.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_director_scene_plan');
    }
}

<?php

/** Adds the named global settings preset store; existing global, profile and NPC settings are not changed. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261124120000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Create core_global_settings_preset for named global settings presets';
    }

    /** Keeps each preset's snapshot of the global settings a preset may hold, with a case-insensitive unique name. */
    public function up(Schema $schema): void
    {
        $this->addSql('CREATE TABLE public.core_global_settings_preset ('
            . 'id SERIAL PRIMARY KEY, name VARCHAR(60) NOT NULL, name_key VARCHAR(180) NOT NULL, '
            . 'revision INT NOT NULL, snapshot JSONB NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . "CONSTRAINT core_global_settings_preset_name CHECK (btrim(name) <> ''), "
            . 'CONSTRAINT core_global_settings_preset_revision CHECK (revision > 0), '
            . "CONSTRAINT core_global_settings_preset_snapshot CHECK (jsonb_typeof(snapshot) = 'object'), "
            . 'CONSTRAINT core_global_settings_preset_name_key UNIQUE (name_key))');
    }

    /** Refuses a rollback that would permanently discard authored presets. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Global settings presets would be lost; plan a destructive rollback explicitly.');
    }
}

<?php

/** Stores immutable relationship checkpoints separately from legacy save and NPC history. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261108230000 extends AbstractMigration
{
    /** Retains issued tokens for the lifetime of their playthrough. */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE core_relationship_checkpoint ('
            . 'token UUID PRIMARY KEY, '
            . 'playthrough_id UUID NOT NULL REFERENCES core_playthrough(playthrough_id) ON DELETE CASCADE, '
            . 'version SMALLINT NOT NULL CHECK (version = 1), '
            . 'state JSONB NOT NULL CHECK (jsonb_typeof(state) = \'object\' AND octet_length(state::text) <= 32768), '
            . 'created_at TIMESTAMPTZ NOT NULL DEFAULT NOW())'
        );
        $this->addSql('CREATE INDEX core_relationship_checkpoint_playthrough_idx ON core_relationship_checkpoint (playthrough_id)');
    }

    /** A rollback must retain issued tokens because existing co-saves can reference them. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Issued relationship checkpoint tokens may be referenced by saved games.');
    }
}

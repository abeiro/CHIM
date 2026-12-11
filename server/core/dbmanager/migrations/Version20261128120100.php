<?php

/** Stores exact narrator draft targets and their native apply receipts. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128120100 extends AbstractMigration
{
    /** Names the change in Doctrine status. */
    public function getDescription(): string
    {
        return 'Fence offline narrator drafts to an explicitly observed checkpoint';
    }

    /** Adds branch-targeted drafts and preserves legacy edits without targeting them. */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_narrator_observed ADD parent_token UUID, ADD target_id UUID, ADD observed_session UUID');
        $this->addSql('CREATE TABLE core_narrator_draft (
            playthrough_id UUID NOT NULL,
            narrator_id UUID NOT NULL,
            revision INTEGER NOT NULL,
            changes JSONB NOT NULL CHECK (jsonb_typeof(changes) = \'object\'),
            parent_token UUID,
            target_id UUID,
            prepared_token UUID,
            prepared_session UUID,
            applied BOOLEAN NOT NULL DEFAULT false,
            PRIMARY KEY (playthrough_id, narrator_id),
            FOREIGN KEY (playthrough_id, narrator_id) REFERENCES core_narrator_authored (playthrough_id, narrator_id) ON DELETE CASCADE,
            CHECK ((parent_token IS NULL) = (target_id IS NULL)),
            CHECK ((prepared_token IS NULL) = (prepared_session IS NULL)),
            CHECK (NOT applied OR prepared_token IS NOT NULL)
        )');
        // Preserve ambiguous legacy edits as drafts with no automatic destination.
        $this->addSql(<<<'SQL'
            INSERT INTO core_narrator_draft (playthrough_id, narrator_id, revision, changes)
            SELECT authored.playthrough_id, authored.narrator_id, authored.revision, proposed.changes
            FROM core_narrator_authored AS authored
            LEFT JOIN core_narrator_observed AS observed ON observed.playthrough_id = authored.playthrough_id
            CROSS JOIN LATERAL (
                SELECT jsonb_object_agg(field.key, authored.settings->field.key) AS changes
                FROM jsonb_each(authored.field_revisions) AS field
                WHERE (field.value #>> '{}')::integer > GREATEST(
                    COALESCE(authored.imported_revision, 0),
                    COALESCE((observed.applied->>authored.narrator_id::text)::integer, 0)
                )
            ) AS proposed
            WHERE proposed.changes IS NOT NULL
              AND (authored.narrator_id <> '6e617272-6174-4f72-8d65-6661756c7401' OR authored.revision > 1)
            SQL);
    }

    /** Removes this migration’s draft storage and observation columns. */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE core_narrator_draft');
        $this->addSql('ALTER TABLE core_narrator_observed DROP parent_token, DROP target_id, DROP observed_session');
    }
}

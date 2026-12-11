<?php

/**
 * Adds the Oghma knowledge tables: supplied articles, authored additions, and the catalog import record.
 *
 * core_oghma_article holds the articles of the pinned catalog package and is
 * only written by the explicit catalog import. core_oghma_custom holds
 * authored additions by topic, with no foreign key to the articles, so a
 * catalog import never deletes or changes them. core_oghma_catalog_state has
 * a single row, empty until the first import; imports and changes to
 * additions lock it so they never run at the same time.
 *
 * None of the tables refers to an NPC: which NPC knows what is decided from
 * the NPC's own knowledge tags when a prompt is built.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105230000 extends AbstractMigration
{
    /**
     * Creates the three tables and the empty catalog state row.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_oghma_article ('
            . 'topic TEXT NOT NULL, '
            . "aliases TEXT NOT NULL DEFAULT '', retrieval_phrases TEXT NOT NULL DEFAULT '', "
            . "basic_text TEXT NOT NULL DEFAULT '', basic_tags TEXT NOT NULL DEFAULT '', "
            . "advanced_text TEXT NOT NULL DEFAULT '', advanced_tags TEXT NOT NULL DEFAULT '', "
            . "keywords TEXT NOT NULL DEFAULT '', category TEXT NOT NULL DEFAULT '', "
            . 'catalog_version TEXT NOT NULL, row_sha256 VARCHAR(64) NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (topic)'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_oghma_custom ('
            . 'topic TEXT NOT NULL, '
            . "kind TEXT NOT NULL CONSTRAINT core_oghma_custom_kind_check CHECK (kind IN ('addition', 'custom_only')), "
            . "source TEXT NOT NULL CONSTRAINT core_oghma_custom_source_check CHECK (source IN ('manual', 'legacy')), "
            . 'basic_text TEXT DEFAULT NULL, basic_tags TEXT DEFAULT NULL, '
            . 'advanced_text TEXT DEFAULT NULL, advanced_tags TEXT DEFAULT NULL, '
            . "provenance JSONB NOT NULL DEFAULT '{}', "
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (topic)'
            . ')'
        );
        $this->addSql('CREATE INDEX core_oghma_custom_kind_idx ON public.core_oghma_custom (kind)');

        $this->addSql(
            'CREATE TABLE public.core_oghma_catalog_state ('
            . 'id SMALLINT NOT NULL CONSTRAINT core_oghma_catalog_state_single_check CHECK (id = 1), '
            . 'catalog_version TEXT DEFAULT NULL, articles_sha256 VARCHAR(64) DEFAULT NULL, '
            . 'manifest_sha256 VARCHAR(64) DEFAULT NULL, row_count INTEGER DEFAULT NULL, '
            . 'imported_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'PRIMARY KEY (id)'
            . ')'
        );
        $this->addSql('INSERT INTO public.core_oghma_catalog_state (id) VALUES (1) ON CONFLICT (id) DO NOTHING');
    }

    /**
     * Drops the three tables, authored additions included.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_oghma_catalog_state');
        $this->addSql('DROP TABLE public.core_oghma_custom');
        $this->addSql('DROP TABLE public.core_oghma_article');
    }
}

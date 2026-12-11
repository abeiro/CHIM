<?php

/**
 * Adds core_oghma_subject: which Oghma topic is the article about an NPC, keyed by the NPC's base record.
 *
 * A catalog package may list subjects (plugin, local FormID of the base NPC_ record, topic). The import
 * stores them here so retrieval can tell which article is about the NPC who is speaking, and later work
 * can append to an NPC's own article. There is no foreign key to the articles: a subject may name a
 * supplied article or a custom-only topic, and no import or edit ever deletes one through a cascade.
 * One base record belongs to at most one topic; one topic may have several base records (an NPC the game
 * defines more than once). Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202233000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the Oghma subject bindings of NPC articles';
    }

    /**
     * Creates the subject table and its topic index.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_subject ('
            . "plugin TEXT NOT NULL CONSTRAINT core_oghma_subject_plugin_check CHECK (plugin <> '' AND plugin = lower(plugin)), "
            . "formid VARCHAR(8) NOT NULL CONSTRAINT core_oghma_subject_formid_check CHECK (formid ~ '^[0-9A-F]{8}$'), "
            . 'topic TEXT NOT NULL, '
            . "origin TEXT NOT NULL CONSTRAINT core_oghma_subject_origin_check CHECK (origin IN ('package')), "
            . 'catalog_version TEXT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (plugin, formid)'
            . ')'
        );
        $this->addSql('CREATE INDEX IF NOT EXISTS core_oghma_subject_topic_idx ON core_oghma_subject (topic)');
    }

    /**
     * Drops the subject table; articles and additions are untouched.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_oghma_subject');
    }
}

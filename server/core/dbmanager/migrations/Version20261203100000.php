<?php

/**
 * Adds core_oghma_reader_tags: the knowledge tags an NPC with an Oghma article carries when it reads other articles.
 *
 * A catalog package may list them (reader_tags.json): for each NPC topic, the tags of where it lives, its factions,
 * the small groups and homes it shares, its trade, and one tag for each person it knows directly. Retrieval adds the
 * reader tags of the speaking NPC's own topics (its subject bindings) to the knowledge tags stored on the NPC, so an
 * article's advanced level reaches the people who know that NPC. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261203100000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the Oghma reader tags of NPCs with an article';
    }

    /**
     * Creates the reader tags table, one row per topic.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE IF NOT EXISTS core_oghma_reader_tags ('
            . 'topic TEXT NOT NULL, '
            . 'tags TEXT NOT NULL, '
            . 'catalog_version TEXT NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (topic)'
            . ')'
        );
    }

    /**
     * Drops the reader tags; articles and bindings are untouched.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE IF EXISTS core_oghma_reader_tags');
    }
}

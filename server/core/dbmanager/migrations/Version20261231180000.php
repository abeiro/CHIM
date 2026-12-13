<?php

/** Index English word forms without changing the language-neutral memory index. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231180000 extends AbstractMigration {
    /** Describe the search index in the updater. */
    public function getDescription(): string {
        return 'Index English word forms in NPC memories';
    }

    /** Match the text and tag weights used by memory recall. */
    public function up(Schema $schema): void {
        $this->addSql(
            'CREATE INDEX core_memory_english_idx ON core_memory USING GIN (('
            . "setweight(to_tsvector('english', coalesce(text, '')), 'A') || "
            . "setweight(to_tsvector('english', coalesce(tags, '')), 'B')))"
        );
    }

    /** Keep the original index and all stored vectors on rollback. */
    public function down(Schema $schema): void {
        $this->addSql('DROP INDEX core_memory_english_idx');
    }
}

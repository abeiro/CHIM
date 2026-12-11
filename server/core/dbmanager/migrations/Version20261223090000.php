<?php

/**
 * Drops core_memory.embedding_768 and its HNSW index, which nothing searched or wrote.
 *
 * Memory search uses embedding_384 (minime-384) only. A memory that had a
 * vector in embedding_768 and none in embedding_384 loses its model name and
 * embedding time first, so the memory-embedding worker gives it a minime-384
 * vector instead of leaving it out of vector search.
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261223090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Drop the unused core_memory.embedding_768 column and its index';
    }

    /**
     * Queues 768-only memories for a minime-384 vector, then drops the index and the column.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            DO $do$
            BEGIN
                IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_schema = current_schema()
                    AND table_name = 'core_memory' AND column_name = 'embedding_768') THEN
                    EXECUTE format('UPDATE %I.core_memory SET embedding_model = NULL, embedded_at = NULL '
                        || 'WHERE embedding_768 IS NOT NULL AND embedding_384 IS NULL', current_schema());
                END IF;
            END
            $do$
            SQL);
        $this->addSql('DROP INDEX IF EXISTS core_memory_emb768_idx');
        $this->addSql('ALTER TABLE core_memory DROP COLUMN IF EXISTS embedding_768');
    }

    /**
     * Adds the empty column and its index back; the dropped vectors are not restored.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_memory ADD COLUMN IF NOT EXISTS embedding_768 vector(768) DEFAULT NULL');
        $this->addSql(
            'CREATE INDEX IF NOT EXISTS core_memory_emb768_idx ON core_memory USING hnsw (embedding_768 vector_cosine_ops)'
        );
    }
}

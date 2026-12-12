<?php

/**
 * Clears the minime-384 vectors of memories that have tags, so the memory-embedding worker makes them again from text and tags.
 *
 * The worker now embeds a memory's text followed by its tags
 * (Memory::embeddingInput()). Vectors made before from the text alone are
 * cleared, with their embedding time; the model name stays minime-384, so
 * the worker picks them up again and memory search finds them by full-text
 * rank meanwhile. Memories without tags embed the same text as before and
 * keep their vectors, and another model's vectors are left alone.
 *
 * Running it again only queues the tagged memories once more; the worker
 * makes the same vectors.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261227090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Embed memories again from their text and tags';
    }

    /**
     * Clears the text-only vectors of tagged minime-384 memories.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "UPDATE core_memory SET embedding_384 = NULL, embedded_at = NULL "
            . "WHERE embedding_384 IS NOT NULL AND embedding_model = 'minime-384' AND btrim(tags) <> ''"
        );
    }

    /**
     * Changes nothing: vectors made from text and tags work as well as the cleared ones did.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('SELECT 1');
    }
}

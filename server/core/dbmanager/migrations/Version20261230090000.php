<?php

/**
 * Turns reasoning off, and raises the answer limit to 500, on the seeded GLM-5.2 connector that a user has not changed.
 *
 * The seed (Version20261027162000) gave connector 7, the Powerful chat
 * mode, z-ai/glm-5.2 with reasoning on and max_tokens 250. Replaying real
 * NPC dialogue requests showed 4 of 16 answers cut off at that limit, while
 * the same model with reasoning off and 500 tokens answered 16 of 16 at
 * about the same quality. Only a row that still holds those seeded values
 * changes, so a connector the user edited is left as it is.
 *
 * Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261230090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Seeded GLM-5.2 connector: reasoning off, 500 answer tokens';
    }

    /**
     * Updates connector 7 only while it holds the seeded model, reasoning flag and limit.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "UPDATE core_llm_connector SET reasoning_model = 0, max_tokens = 500 "
            . "WHERE id = 7 AND model = 'z-ai/glm-5.2' AND reasoning_model = 1 AND max_tokens = 250"
        );
    }

    /**
     * Puts the seeded values back on connector 7 when it holds the values up() wrote.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            "UPDATE core_llm_connector SET reasoning_model = 1, max_tokens = 250 "
            . "WHERE id = 7 AND model = 'z-ai/glm-5.2' AND reasoning_model = 0 AND max_tokens = 500"
        );
    }
}

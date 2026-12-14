<?php

/** Keeps direct clips separate from the stock catalog's mandatory idle record checks. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261231190000 extends AbstractMigration
{
    /** Identify the new mapping storage in migration output. */
    public function getDescription(): string
    {
        return 'Store optional animation pack clips and actor restrictions';
    }

    /** One globally unique author ID per clip, with no save or actor state. */
    public function up(Schema $schema): void
    {
        $this->addSql(<<<'SQL'
            CREATE TABLE IF NOT EXISTS core_gesture_clip (
                id VARCHAR(58) PRIMARY KEY CHECK (id ~ '^[A-Za-z][A-Za-z0-9_]*$'),
                name VARCHAR(80) NOT NULL,
                category VARCHAR(48) NOT NULL CHECK (category ~ '^[a-z][a-z0-9_]*$'),
                mod VARCHAR(100) NOT NULL,
                animation VARCHAR(220) NOT NULL,
                gender VARCHAR(6) NOT NULL CHECK (gender IN ('any','female','male')),
                enabled BOOLEAN NOT NULL
            )
            SQL);
    }

    /** Never silently discard imported mappings on rollback. */
    public function down(Schema $schema): void
    {
        $this->abortIf((bool) $this->connection->fetchOne('SELECT 1 FROM core_gesture_clip LIMIT 1'), 'Export and remove animation packs first.');
        $this->addSql('DROP TABLE core_gesture_clip');
    }
}

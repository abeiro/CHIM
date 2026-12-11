<?php

/** Moves the previous global MCP setting values to one installation-wide access mode. */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261127100000 extends AbstractMigration
{
    /** Describes the migration in the status list. */
    public function getDescription(): string
    {
        return 'Move the effective MCP access mode into an administrator-controlled policy';
    }

    /** Consumes the old switches and stores their effective mode in the same statement. */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE mcp_access_policy ('
            . 'policy_id SMALLINT PRIMARY KEY CHECK (policy_id = 1), '
            . "access_mode TEXT NOT NULL CHECK (access_mode IN ('off', 'read-only', 'read-write')))"
        );
        // Strict JSON booleans match the old checks. Disabled MCP ignores any write opt-in.
        $this->addSql(
            'WITH retired AS (DELETE FROM core_config_setting '
            . "WHERE config_key IN ('mcp.enabled', 'mcp.allow_writes') RETURNING config_key, config_value) "
            . 'INSERT INTO mcp_access_policy (policy_id, access_mode) SELECT 1, CASE '
            . "WHEN NOT EXISTS (SELECT 1 FROM retired WHERE config_key = 'mcp.enabled' "
            . "AND config_value = 'true'::jsonb) THEN 'off' "
            . "WHEN EXISTS (SELECT 1 FROM retired WHERE config_key = 'mcp.allow_writes' "
            . "AND config_value = 'true'::jsonb) THEN 'read-write' ELSE 'read-only' END"
        );
    }

    /** Prevents an automatic rollback from reopening the old Settings write path. */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('A rollback would return MCP permissions to the Settings API.');
    }
}

<?php

/** Converts zoneless times that NOW() wrote in the database server's own zone to UTC, as the server reads them. */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270124090000 extends AbstractMigration {
    // The zone sessions had before Database set UTC: the session's reset value. UTC makes every update a no-op.
    private const ZONE = "(SELECT reset_val FROM pg_settings WHERE name = 'TimeZone')";

    // The zoneless columns only SQL NOW() or a CURRENT_TIMESTAMP default write. Columns PHP writes are already in UTC.
    private const COLUMNS = [
        'core_playthrough' => ['created_at', 'updated_at', 'background_updated_at'],
        'core_relationship_config' => ['created_at', 'updated_at'],
        'core_save_point' => ['created_at'],
        'core_timeline_control' => ['updated_at'],
    ];

    // Stored playthrough copies keep their save points' created_at; a restore matches them against core_save_point.
    // Their rows are immutable (<table>_immutable trigger), so the trigger is off for this rewrite only, in the same transaction.
    private const COPY_TABLES = ['core_playthrough_copy', 'core_playthrough_copy_recovery'];

    /** Identify the conversion in server status. */
    public function getDescription(): string {
        return 'Store zoneless playthrough, save point and relationship times in UTC';
    }

    /** Server zone to UTC. */
    public function up(Schema $schema): void {
        $this->convert(self::ZONE, "'UTC'");
    }

    /** UTC back to the server zone. */
    public function down(Schema $schema): void {
        $this->convert("'UTC'", self::ZONE);
    }

    /** Rewrites every listed column, and the save point times inside stored copies, from one zone to the other. */
    private function convert(string $from, string $to): void {
        $shift = static fn (string $value): string => "(({$value}) AT TIME ZONE {$from}) AT TIME ZONE {$to}";
        foreach (self::COLUMNS as $table => $columns) {
            $assignments = implode(', ', array_map(static fn (string $column): string => "{$column} = " . $shift($column), $columns));
            $this->addSql("UPDATE {$table} SET {$assignments}");
        }
        foreach (self::COPY_TABLES as $table) {
            $this->addSql("ALTER TABLE {$table} DISABLE TRIGGER {$table}_immutable");
            $this->addSql(
                "UPDATE {$table} c SET payload = jsonb_set(c.payload, '{save_points}', (
                    SELECT COALESCE(jsonb_agg(CASE WHEN jsonb_typeof(e.point -> 'created_at') = 'string'
                        THEN e.point || jsonb_build_object('created_at', " . $shift("CAST(e.point ->> 'created_at' AS timestamp)") . ")
                        ELSE e.point END ORDER BY e.position), '[]'::jsonb)
                    FROM jsonb_array_elements(c.payload -> 'save_points') WITH ORDINALITY AS e(point, position)))
                 WHERE jsonb_typeof(c.payload -> 'save_points') = 'array'"
            );
            $this->addSql("ALTER TABLE {$table} ENABLE TRIGGER {$table}_immutable");
        }
    }
}

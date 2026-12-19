<?php

/**
 * Lets the Narrators page retire narrators, edit every ordinary narrator setting offline, and show the truth.
 *
 * core_narrator_authored gains retired (hidden from the roster by default and not counted towards the 32-row
 * cap, which the insert trigger now counts without them) and branch_revision (the revision at which the row
 * last mirrored the narrator as a witnessed checkpoint holds it). Its settings may now also hold the welcome,
 * book, random, bored, quest and books-only settings and the seven prompt texts, each optional and checked with
 * the same types and limits as a checkpoint edit (NarratorCheckpoints::settings()). core_narrator_draft gains
 * next_sync: a draft saved while no checkpoint had been reported, which the next witnessed sync of the
 * playthrough applies; older untargeted drafts keep false and still wait to be sent. core_narrator_observed
 * gains selected_id, the narrator the last witnessed checkpoint had selected. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261202130100 extends AbstractMigration
{
    private const BASE = ['name', 'personality', 'background', 'style', 'voice', 'profile_id', 'read_all_history'];

    private const FLAGS = ['welcome_enabled', 'random_enabled', 'bored_enabled', 'quest_comment_enabled', 'books_only_narrator'];

    // Whole numbers with their inclusive range.
    private const NUMBERS = [
        'welcome_cooldown' => [1, 1440],
        'book_lines_per_batch' => [1, 9007199254740991],
        'random_chance' => [1, 100],
        'random_cooldown' => [0, 10],
        'bored_chance' => [1, 100],
        'quest_comment_chance' => [0, 100],
        'quest_comment_cooldown' => [1, 60],
    ];

    // Prompt texts with their byte limits.
    private const TEXTS = [
        'prompt_head' => 2000,
        'goals' => 1000,
        'oghma_knowledge_tags' => 500,
        'welcome_prompt' => 600,
        'random_prompt' => 600,
        'bored_prompt' => 600,
        'quest_comment_prompt' => 600,
    ];

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Retire offline narrators, edit every narrator setting offline, and remember the witnessed selection';
    }

    /**
     * Adds the columns, counts only active rows towards the cap and widens the settings check.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_narrator_authored ADD COLUMN IF NOT EXISTS retired BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'ADD COLUMN IF NOT EXISTS branch_revision INTEGER DEFAULT NULL'
        );
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_narrator_authored_limit() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . 'BEGIN '
            . 'IF NOT NEW.retired AND (SELECT COUNT(*) FROM core_narrator_authored WHERE playthrough_id = NEW.playthrough_id AND NOT retired) >= 32 THEN '
            . "RAISE EXCEPTION 'narrator limit' USING ERRCODE = 'check_violation'; "
            . 'END IF; '
            . 'RETURN NEW; '
            . 'END $$'
        );
        $this->addSql('ALTER TABLE core_narrator_authored DROP CONSTRAINT IF EXISTS core_narrator_authored_settings_shape');
        $this->addSql('ALTER TABLE core_narrator_authored ADD CONSTRAINT core_narrator_authored_settings_shape CHECK (' . self::settingsCheck() . ')');
        $this->addSql('ALTER TABLE core_narrator_draft ADD COLUMN IF NOT EXISTS next_sync BOOLEAN NOT NULL DEFAULT FALSE');
        $this->addSql('ALTER TABLE core_narrator_observed ADD COLUMN IF NOT EXISTS selected_id UUID DEFAULT NULL');
    }

    /**
     * Restores the base-only settings check and the cap over every row, then drops the columns.
     *
     * A row holding any of the wider settings must be cleared first, or the narrower check refuses it.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_narrator_observed DROP COLUMN IF EXISTS selected_id');
        $this->addSql('ALTER TABLE core_narrator_draft DROP COLUMN IF EXISTS next_sync');
        $this->addSql('ALTER TABLE core_narrator_authored DROP CONSTRAINT IF EXISTS core_narrator_authored_settings_shape');
        $this->addSql(
            'ALTER TABLE core_narrator_authored ADD CONSTRAINT core_narrator_authored_settings_shape CHECK ('
            . self::baseCheck("(settings - ARRAY['" . implode("', '", self::BASE) . "']) = '{}'::jsonb") . ')'
        );
        $this->addSql(
            'CREATE OR REPLACE FUNCTION core_narrator_authored_limit() RETURNS trigger LANGUAGE plpgsql AS $$ '
            . 'BEGIN '
            . 'IF (SELECT COUNT(*) FROM core_narrator_authored WHERE playthrough_id = NEW.playthrough_id) >= 32 THEN '
            . "RAISE EXCEPTION 'narrator limit' USING ERRCODE = 'check_violation'; "
            . 'END IF; '
            . 'RETURN NEW; '
            . 'END $$'
        );
        $this->addSql('ALTER TABLE core_narrator_authored DROP COLUMN IF EXISTS branch_revision, DROP COLUMN IF EXISTS retired');
    }

    /**
     * The widened check: the base fields as before, plus each optional setting with its type and limit.
     *
     * A later migration that adds an optional switch passes it in $extraFlags (Version20270301090000).
     *
     * @param list<string> $extraFlags
     */
    public static function settingsCheck(array $extraFlags = []): string
    {
        $flags = [...self::FLAGS, ...$extraFlags];
        $allowed = [...self::BASE, ...$flags, ...array_keys(self::NUMBERS), 'book_mode', ...array_keys(self::TEXTS)];
        $parts = [self::baseCheck("(settings - ARRAY['" . implode("', '", $allowed) . "']) = '{}'::jsonb")];
        foreach ($flags as $key) {
            $parts[] = "(NOT jsonb_exists(settings, '{$key}') OR jsonb_typeof(settings->'{$key}') = 'boolean')";
        }
        foreach (self::NUMBERS as $key => [$min, $max]) {
            $parts[] = "(NOT jsonb_exists(settings, '{$key}') OR (jsonb_typeof(settings->'{$key}') = 'number' "
                . "AND (settings->>'{$key}') ~ '^[0-9]{1,16}$' AND (settings->>'{$key}')::numeric BETWEEN {$min} AND {$max}))";
        }
        $parts[] = "(NOT jsonb_exists(settings, 'book_mode') OR (jsonb_typeof(settings->'book_mode') = 'string' "
            . "AND settings->>'book_mode' IN ('auto', 'stop')))";
        foreach (self::TEXTS as $key => $limit) {
            $parts[] = "(NOT jsonb_exists(settings, '{$key}') OR (jsonb_typeof(settings->'{$key}') = 'string' "
                . "AND octet_length(settings->>'{$key}') <= {$limit}))";
        }

        return implode(' AND ', $parts);
    }

    /**
     * The base fields' check of Version20261128030000, with the given rule for keys outside the allowed set.
     */
    private static function baseCheck(string $onlyAllowed): string
    {
        return "jsonb_typeof(settings) = 'object' "
            . 'AND ' . $onlyAllowed . ' '
            . "AND jsonb_exists_all(settings, ARRAY['" . implode("', '", self::BASE) . "']) "
            . "AND jsonb_typeof(settings->'name') = 'string' AND octet_length(settings->>'name') BETWEEN 1 AND 120 "
            . "AND jsonb_typeof(settings->'personality') = 'string' AND octet_length(settings->>'personality') <= 4000 "
            . "AND jsonb_typeof(settings->'background') = 'string' AND octet_length(settings->>'background') <= 8000 "
            . "AND jsonb_typeof(settings->'style') = 'string' AND octet_length(settings->>'style') <= 4000 "
            . "AND jsonb_typeof(settings->'voice') = 'string' AND octet_length(settings->>'voice') <= 256 "
            . "AND jsonb_typeof(settings->'read_all_history') = 'boolean' "
            . "AND (jsonb_typeof(settings->'profile_id') = 'null' OR ("
            . "jsonb_typeof(settings->'profile_id') = 'number' "
            . "AND (settings->>'profile_id') ~ '^[1-9][0-9]{0,9}$' "
            . "AND (settings->>'profile_id')::numeric <= 2147483647"
            . '))';
    }
}

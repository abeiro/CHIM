<?php

/**
 * Remembers a witnessed narrator roster and makes an offline create retry-safe.
 *
 * core_narrator_observed holds one row per playthrough: the bound objects and the
 * authored revisions taken from the checkpoint the game had already applied.
 * No row means that playthrough has never been witnessed. A row whose objects
 * are empty means the witnessed parent confirmed an empty roster. The row stores
 * no binding, form id, history or checkpoint token.
 *
 * core_narrator_authored gains an optional create request. Several creates may
 * omit it. One request id belongs to one narrator of that playthrough, together
 * with the digest of the settings that create stored.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261128040000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Remember witnessed narrator objects and idempotent offline creates';
    }

    /**
     * Adds the observation row and the optional create key.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'ALTER TABLE core_narrator_authored '
            . 'ADD create_request_id UUID, '
            . 'ADD create_digest TEXT, '
            . 'ADD CONSTRAINT core_narrator_authored_create_request_pair CHECK ('
            . '(create_request_id IS NULL AND create_digest IS NULL) '
            . "OR (create_request_id IS NOT NULL AND create_digest IS NOT NULL AND create_digest ~ '^[0-9a-f]{64}$'))"
        );
        $this->addSql(
            'CREATE UNIQUE INDEX core_narrator_authored_create_request '
            . 'ON core_narrator_authored (playthrough_id, create_request_id) '
            . 'WHERE create_request_id IS NOT NULL'
        );
        $this->addSql(
            'CREATE TABLE core_narrator_observed ('
            . 'playthrough_id UUID NOT NULL, '
            . 'objects JSONB NOT NULL, '
            . 'applied JSONB NOT NULL, '
            . 'CONSTRAINT core_narrator_observed_pkey PRIMARY KEY (playthrough_id), '
            . 'CONSTRAINT core_narrator_observed_types CHECK ('
            . "jsonb_typeof(objects) = 'array' AND jsonb_typeof(applied) = 'object'), "
            . 'CONSTRAINT core_narrator_observed_playthrough_fk FOREIGN KEY (playthrough_id) '
            . 'REFERENCES core_playthrough (playthrough_id) ON DELETE CASCADE)'
        );
        $this->addSql(<<<'SQL'
            CREATE OR REPLACE FUNCTION core_narrator_observed_shape() RETURNS trigger LANGUAGE plpgsql AS $fn$
            DECLARE
                entry jsonb;
                applied_key text;
                applied_value jsonb;
                object_count integer;
                distinct_ids integer;
                applied_count integer;
            BEGIN
                SELECT COUNT(*), COUNT(DISTINCT element->>'id') INTO object_count, distinct_ids
                FROM jsonb_array_elements(NEW.objects) AS element;
                IF object_count > 32 OR object_count IS DISTINCT FROM distinct_ids THEN
                    RAISE EXCEPTION 'narrator observation' USING ERRCODE = 'check_violation';
                END IF;
                FOR entry IN SELECT jsonb_array_elements(NEW.objects) LOOP
                    IF jsonb_typeof(entry) <> 'object'
                        OR (entry - ARRAY['id', 'name', 'voice', 'profile_id', 'personality', 'background', 'style']) <> '{}'::jsonb
                        OR NOT jsonb_exists_all(entry, ARRAY['id', 'name', 'voice', 'profile_id'])
                        OR jsonb_typeof(entry->'id') <> 'string'
                        OR (entry->>'id') !~ '^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$'
                        OR jsonb_typeof(entry->'name') <> 'string'
                        OR octet_length(entry->>'name') < 1 OR octet_length(entry->>'name') > 120
                        OR jsonb_typeof(entry->'voice') <> 'string'
                        OR octet_length(entry->>'voice') > 256
                        OR NOT (
                            jsonb_typeof(entry->'profile_id') = 'null'
                            OR (
                                jsonb_typeof(entry->'profile_id') = 'number'
                                AND (entry->>'profile_id') ~ '^[1-9][0-9]{0,9}$'
                                AND (entry->>'profile_id')::numeric <= 2147483647
                            )
                        )
                        OR (
                            jsonb_exists(entry, 'personality')
                            AND (
                                jsonb_typeof(entry->'personality') <> 'string'
                                OR octet_length(entry->>'personality') < 1
                                OR octet_length(entry->>'personality') > 4000
                            )
                        )
                        OR (
                            jsonb_exists(entry, 'background')
                            AND (
                                jsonb_typeof(entry->'background') <> 'string'
                                OR octet_length(entry->>'background') < 1
                                OR octet_length(entry->>'background') > 8000
                            )
                        )
                        OR (
                            jsonb_exists(entry, 'style')
                            AND (
                                jsonb_typeof(entry->'style') <> 'string'
                                OR octet_length(entry->>'style') < 1
                                OR octet_length(entry->>'style') > 4000
                            )
                        )
                    THEN
                        RAISE EXCEPTION 'narrator observation' USING ERRCODE = 'check_violation';
                    END IF;
                END LOOP;
                SELECT COUNT(*) INTO applied_count FROM jsonb_each(NEW.applied);
                IF applied_count > 32 THEN
                    RAISE EXCEPTION 'narrator observation' USING ERRCODE = 'check_violation';
                END IF;
                FOR applied_key, applied_value IN SELECT * FROM jsonb_each(NEW.applied) LOOP
                    IF applied_key !~ '^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$'
                        OR jsonb_typeof(applied_value) <> 'number'
                        OR (applied_value #>> '{}') !~ '^[1-9][0-9]{0,9}$'
                        OR (applied_value #>> '{}')::numeric > 2147483647
                    THEN
                        RAISE EXCEPTION 'narrator observation' USING ERRCODE = 'check_violation';
                    END IF;
                END LOOP;
                RETURN NEW;
            END $fn$
            SQL);
        $this->addSql('DROP TRIGGER IF EXISTS core_narrator_observed_shape ON core_narrator_observed');
        $this->addSql(
            'CREATE TRIGGER core_narrator_observed_shape BEFORE INSERT OR UPDATE ON core_narrator_observed '
            . 'FOR EACH ROW EXECUTE FUNCTION core_narrator_observed_shape()'
        );
    }

    /**
     * Removes the observation row and the optional create key.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TRIGGER IF EXISTS core_narrator_observed_shape ON core_narrator_observed');
        $this->addSql('DROP FUNCTION IF EXISTS core_narrator_observed_shape()');
        $this->addSql('DROP TABLE IF EXISTS core_narrator_observed');
        $this->addSql('DROP INDEX IF EXISTS core_narrator_authored_create_request');
        $this->addSql('ALTER TABLE core_narrator_authored DROP CONSTRAINT IF EXISTS core_narrator_authored_create_request_pair');
        $this->addSql('ALTER TABLE core_narrator_authored DROP COLUMN IF EXISTS create_digest, DROP COLUMN IF EXISTS create_request_id');
    }
}

<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Selects Parakeet for a fresh database, after core_stt_connector exists.
 *
 * Version20261029110000 cannot insert the row: this table is created later.
 * The write runs only while dialogue.connector.global_only is true and
 * stt.connector_id is not stored. A stored choice, including 0, stays. A
 * database without the fresh marker is not changed. The connector is matched
 * by driver, label, loopback transcriptions URL, model text and an empty
 * badge, never by a local id.
 */
final class Version20261128023000 extends AbstractMigration
{
    private const URL = 'http://127.0.0.1:8022/v1/audio/transcriptions';
    private const MODEL = 'parakeet-tdt-0.6b-v3';

    /**
     * Describes the migration for the status list.
     */
    public function getDescription(): string
    {
        return 'Seeds Parakeet speech input for a fresh install after the STT table exists.';
    }

    /**
     * Inserts the keyless Parakeet connector when the fresh marker still has no speech choice, then selects it.
     */
    public function up(Schema $schema): void
    {
        $match = $this->match();
        $fresh = $this->freshUnset();
        $this->addSql(
            'INSERT INTO public.core_stt_connector (driver, label, metadata, api_badge_id, url) '
            . "SELECT 'openai', 'Parakeet', '{\"model\":\"" . self::MODEL . "\"}'::jsonb, NULL, '" . self::URL . "' "
            . "WHERE {$fresh} AND NOT EXISTS (SELECT 1 FROM public.core_stt_connector WHERE {$match})"
        );
        $this->addSql(
            'INSERT INTO public.core_config_setting (config_key, config_value) '
            . "SELECT 'stt.connector_id', to_jsonb(id) FROM public.core_stt_connector WHERE {$match} AND {$fresh} "
            . 'ORDER BY id LIMIT 1 ON CONFLICT (config_key) DO NOTHING'
        );
    }

    /**
     * Removes the fresh selection and the connector when both still match the seed and nothing else uses it.
     */
    public function down(Schema $schema): void
    {
        $match = $this->match();
        $fresh = "EXISTS (SELECT 1 FROM public.core_config_setting WHERE config_key = 'dialogue.connector.global_only' "
            . "AND config_value = 'true'::jsonb)";
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'stt.connector_id' AND {$fresh} "
            . "AND config_value IN (SELECT to_jsonb(id) FROM public.core_stt_connector WHERE {$match})"
        );
        $this->addSql(
            "DELETE FROM public.core_stt_connector WHERE {$match} AND {$fresh} "
            . 'AND NOT EXISTS (SELECT 1 FROM public.core_config_setting s WHERE s.config_value = to_jsonb(core_stt_connector.id) '
            . "AND s.config_key LIKE '%connector_id')"
        );
    }

    /**
     * The Parakeet row: OpenAI-compatible driver, documented loopback endpoint, model text, no secret.
     */
    private function match(): string
    {
        return "driver = 'openai' AND label = 'Parakeet' AND url = '" . self::URL . "' "
            . "AND metadata ->> 'model' = '" . self::MODEL . "' AND api_badge_id IS NULL";
    }

    /**
     * True only for the fresh marker while speech input has no stored row.
     */
    private function freshUnset(): string
    {
        return "EXISTS (SELECT 1 FROM public.core_config_setting WHERE config_key = 'dialogue.connector.global_only' "
            . "AND config_value = 'true'::jsonb) "
            . "AND NOT EXISTS (SELECT 1 FROM public.core_config_setting WHERE config_key = 'stt.connector_id')";
    }
}

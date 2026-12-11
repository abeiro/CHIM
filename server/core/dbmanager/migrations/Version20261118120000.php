<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Seeds a Background Life connector for the catalog. Fresh installs leave the
 * task override empty and inherit the Large connector when model calls are enabled.
 * Older installs keep the historical assignment when no choice was already saved.
 */
final class Version20261118120000 extends AbstractMigration
{
    // SQL literals; the values hold no quote, so they are written as they are.
    private const LABEL_SQL = "'Background Life · google/gemma-4-26b-a4b-it'";
    private const MODEL_SQL = "'google/gemma-4-26b-a4b-it'";

    /**
     * Describes the migration for the migrations status list.
     */
    public function getDescription(): string
    {
        return 'Adds the Background Life LLM connector and preserves the legacy default assignment.';
    }

    /**
     * Inserts the connector unless it exists, then selects it unless a value is already stored.
     */
    public function up(Schema $schema): void
    {
        $label = self::LABEL_SQL;
        $model = self::MODEL_SQL;
        $this->addSql(
            'INSERT INTO public.core_llm_connector '
            . '(label, metadata, url, model, provider, driver, reasoning_model, max_tokens, enforce_json, prefill_json, '
            . 'api_badge_id, json_schema, temperature, service) '
            . "SELECT {$label}, '{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, "
            . "\"extra_parameters_enabled\": false}'::jsonb, 'https://openrouter.ai/api/v1/chat/completions', {$model}, 'google', "
            . "'openrouterjson', 0, 2048, 1, 0, "
            . "COALESCE((SELECT api_badge_id FROM public.core_llm_connector WHERE model = {$model} AND api_badge_id IS NOT NULL "
            . "ORDER BY id LIMIT 1), (SELECT MIN(id) FROM public.core_api_badge)), 0, 0.8, 'openrouter' "
            . "WHERE NOT EXISTS (SELECT 1 FROM public.core_llm_connector WHERE label = {$label})"
        );
        $this->addSql(
            'INSERT INTO public.core_config_setting (config_key, config_value) '
            . "SELECT 'bgl.llm_connector_id', to_jsonb(id) FROM public.core_llm_connector WHERE label = {$label} "
            . "AND NOT EXISTS (SELECT 1 FROM public.core_config_setting "
            . "WHERE config_key = 'dialogue.connector.global_only' AND config_value = 'true'::jsonb) "
            . 'ORDER BY id LIMIT 1 ON CONFLICT (config_key) DO NOTHING'
        );
    }

    /**
     * Removes the selection when it still points at the seeded connector, then the connector if nothing else uses it.
     */
    public function down(Schema $schema): void
    {
        $label = self::LABEL_SQL;
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'bgl.llm_connector_id' "
            . "AND config_value IN (SELECT to_jsonb(id) FROM public.core_llm_connector WHERE label = {$label})"
        );
        $this->addSql(
            "DELETE FROM public.core_llm_connector WHERE label = {$label} "
            . 'AND NOT EXISTS (SELECT 1 FROM public.core_config_setting s WHERE s.config_value = to_jsonb(core_llm_connector.id) '
            . "AND s.config_key LIKE '%connector_id%')"
        );
    }
}

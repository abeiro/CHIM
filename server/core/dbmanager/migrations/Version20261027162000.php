<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Seeds the built-in LLM connector configurations.
 *
 * The OpenRouter connectors use API badge 1. A new database has no badges,
 * so an empty "openrouter" badge is created first for the user to fill in.
 */
final class Version20261027162000 extends AbstractMigration
{
    /**
     * Creates the empty OpenRouter badge when needed, then seeds the connectors.
     *
     * An existing badge 1 or "openrouter" label is kept as it is, so a key the
     * user already saved is never overwritten.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "INSERT INTO public.core_api_badge (id, label, api_key) "
            . "VALUES (1, 'openrouter', '') ON CONFLICT DO NOTHING"
        );

        $this->addSql(
            "SELECT setval("
            . "pg_get_serial_sequence('public.core_api_badge', 'id'), "
            . "GREATEST((SELECT MAX(id) FROM public.core_api_badge), 1), true)"
        );

        $this->addSql(
            "INSERT INTO public.core_llm_connector "
            . "(id, label, metadata, url, model, provider, driver, reasoning_model, "
            . "max_tokens, enforce_json, prefill_json, api_badge_id, json_schema, "
            . "temperature, presence_penalty, frequency_penalty, repetition_penalty, "
            . "top_p, top_k, min_p, top_a, service) VALUES "
            . "(1, 'openrouter openai/gpt-oss-20b', '{}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'openai/gpt-oss-20b', "
            . "NULL, 'openrouterjson', 0, 250, 0, 0, 1, 0, 1, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL), "
            . "(2, 'mistralai/mistral-small-3.2-24b-instruct', '{}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'mistralai/mistral-small-3.2-24b-instruct', "
            . "'deepinfra/fp8', 'openrouterjson', 0, 2048, 0, 0, 1, 0, 0.8, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(3, 'google/gemini-3-flash-preview', "
            . "'{\"block_none\": false, \"extra_parameters\": [], \"remove_action_prompt\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'google/gemini-3-flash-preview', "
            . "'google', 'openrouterjson', 0, 250, 1, 0, 1, 1, 1, NULL, NULL, 1, 1, NULL, NULL, NULL, 'openrouter'), "
            . "(4, 'google/gemini-3.1-flash-lite', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'google/gemini-3.1-flash-lite', "
            . "'google', 'openrouterjson', 0, NULL, 1, 0, 1, 1, 1, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(5, 'openrouter gemini-2.5-flash-lite', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'google/gemini-2.5-flash', "
            . "'google', 'openrouterjson', 0, 250, 1, 0, 1, 1, 1, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(6, 'minimax/minimax-m3', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'minimax/minimax-m3', "
            . "'minimax', 'openrouterjson', 0, 250, 1, 0, 1, 1, 1, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(7, 'z-ai/glm-5.2', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'z-ai/glm-5.2', "
            . "'z-ai', 'openrouterjson', 1, 250, 1, 0, 1, 1, 1, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(8, 'deepseek/deepseek-v4-flash', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'deepseek/deepseek-v4-flash', "
            . "'deepinfra/fp8', 'openrouterjson', 1, 500, 0, 0, 1, 0, 1, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(9, 'google/gemma-4-26b-a4b-it', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'google/gemma-4-26b-a4b-it', "
            . "'google', 'openrouterjson', 1, 250, 1, 0, 1, 1, 1, NULL, NULL, NULL, 0.95, 64, NULL, NULL, 'openrouter'), "
            . "(10, 'deepseek/deepseek-v3.1-terminus', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'deepseek/deepseek-v3.1-terminus', "
            . "'deepseek', 'openrouterjson', 1, 1024, 0, 0, 1, 0, 0.8, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(11, 'google/gemma-4-26b-a4b-it', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": false}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'google/gemma-4-26b-a4b-it', "
            . "'google', 'openrouterjson', 0, 500, 1, 0, 1, 1, 0.7, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(12, 'typesafe/jev-1.13', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": false}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'typesafe/jev-router', "
            . "'typesafe', 'openrouterjson', 0, 500, 0, 0, 1, 0, 1, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 'openrouter'), "
            . "(13, 'google/gemma-4-31b-it', "
            . "'{\"block_none\": false, \"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, \"extra_parameters_enabled\": true}'::jsonb, "
            . "'https://openrouter.ai/api/v1/chat/completions', 'google/gemma-4-31b-it', "
            . "'google', 'openrouterjson', 1, 1024, 1, 0, 1, 0, 1, NULL, NULL, 1, NULL, NULL, NULL, NULL, 'openrouter') "
            . "ON CONFLICT (id) DO UPDATE SET "
            . "label = EXCLUDED.label, metadata = EXCLUDED.metadata, url = EXCLUDED.url, "
            . "model = EXCLUDED.model, provider = EXCLUDED.provider, driver = EXCLUDED.driver, "
            . "reasoning_model = EXCLUDED.reasoning_model, max_tokens = EXCLUDED.max_tokens, "
            . "enforce_json = EXCLUDED.enforce_json, prefill_json = EXCLUDED.prefill_json, "
            . "api_badge_id = EXCLUDED.api_badge_id, json_schema = EXCLUDED.json_schema, "
            . "temperature = EXCLUDED.temperature, presence_penalty = EXCLUDED.presence_penalty, "
            . "frequency_penalty = EXCLUDED.frequency_penalty, repetition_penalty = EXCLUDED.repetition_penalty, "
            . "top_p = EXCLUDED.top_p, top_k = EXCLUDED.top_k, min_p = EXCLUDED.min_p, "
            . "top_a = EXCLUDED.top_a, service = EXCLUDED.service"
        );

        $this->addSql(
            "SELECT setval("
            . "pg_get_serial_sequence('public.core_llm_connector', 'id'), "
            . "GREATEST((SELECT MAX(id) FROM public.core_llm_connector), 1), true)"
        );
    }

    /**
     * Removes the seeded connectors and keeps the badge, which may hold the user's key.
     */
    public function down(Schema $schema): void
    {
        $this->addSql(
            'DELETE FROM public.core_llm_connector WHERE id BETWEEN 1 AND 13'
        );
    }
}

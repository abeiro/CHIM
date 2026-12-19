<?php

declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Adds the OpenRouter catalog rows Quickstart now sets up: DeepSeek V4.1 Flash and MiMo 2.6 Pro.
 *
 * Quickstart copies an OpenRouter connector's shipped settings from a catalog row with the same model, so each
 * recommended model needs one. A row is added only when no OpenRouter connector for that model exists yet, so a
 * connector the user already made is never changed. DeepSeek V4.1 Flash uses the DeepSeek V4 Flash row's settings.
 * MiMo 2.6 Pro is routed to Xiaomi itself and gets room for its hidden reasoning.
 */
final class Version20270228090000 extends AbstractMigration
{
    private const OPENROUTER = 'https://openrouter.ai/api/v1/chat/completions';
    private const DRIVER = 'openrouterjson';
    private const METADATA = '{"extra_parameters": [], "disable_streaming": false, "remove_action_prompt": false, "extra_parameters_enabled": true}';

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Add the DeepSeek V4.1 Flash and MiMo 2.6 Pro OpenRouter connectors';
    }

    /**
     * Inserts each missing catalog row.
     */
    public function up(Schema $schema): void
    {
        foreach ([
            ['deepseek/deepseek-v4.1-flash', 'deepinfra/fp8', 500],
            ['xiaomi/mimo-v2.6-pro', 'xiaomi/fp8', 1024],
        ] as [$model, $provider, $maxTokens]) {
            $this->addSql(
                'INSERT INTO public.core_llm_connector '
                . '(label, metadata, url, model, provider, driver, reasoning_model, max_tokens, enforce_json, prefill_json, '
                . 'api_badge_id, json_schema, temperature, service) '
                . 'SELECT ?, ?::jsonb, ?, ?, ?, ?, 1, ?, 0, 0, '
                . 'COALESCE((SELECT id FROM public.core_api_badge WHERE id = 1), (SELECT MIN(id) FROM public.core_api_badge)), '
                . "0, 1, 'openrouter' "
                . 'WHERE NOT EXISTS (SELECT 1 FROM public.core_llm_connector WHERE driver = ? AND model = ? AND url = ?)',
                [$model, self::METADATA, self::OPENROUTER, $model, $provider, self::DRIVER, $maxTokens, self::DRIVER, $model, self::OPENROUTER]
            );
        }
    }

    /**
     * Leaves the rows in place: chat routes and settings may point at them.
     */
    public function down(Schema $schema): void
    {
    }
}

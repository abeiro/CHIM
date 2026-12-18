<?php

declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Seeds the default global application settings for a database that is created now.
 *
 * This is the first migration that writes core_config_setting. Doctrine runs it
 * once. A database that already has it applied does not run it again, so its
 * connectors, chat routes and switches stay as they are.
 */
final class Version20261029110000 extends AbstractMigration
{
    private const OPENROUTER = 'https://openrouter.ai/api/v1/chat/completions';
    private const DECISIONS = 'https://openrouter.ai/api/alpha/decisions';
    private const DRIVER = 'openrouterjson';
    private const AUDIO_CPP_URL = 'http://127.0.0.1:8086';
    private const ITT_MODEL = 'google/gemini-2.5-flash';

    /**
     * Writes the fresh chat, decision, director, NPC voice, vision and off switches, and the DeepSeek V4 Pro catalog row.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            "INSERT INTO public.core_config_setting (config_key, config_value) "
            . "VALUES ('PLAYER_TTS', 'false'::jsonb) "
            . "ON CONFLICT (config_key) DO NOTHING"
        );

        // The earlier seed's row 12 is the decision router alias on the chat URL. Point that alias at the pinned decision model.
        $this->addSql(
            'UPDATE public.core_llm_connector SET '
            . "model = 'typesafe/jev-1.13', url = '" . self::DECISIONS . "' "
            . "WHERE id = 12 AND driver = '" . self::DRIVER . "' "
            . "AND model = 'typesafe/jev-router' AND url = '" . self::OPENROUTER . "'"
        );

        $this->addSql(
            'INSERT INTO public.core_llm_connector '
            . '(label, metadata, url, model, provider, driver, reasoning_model, max_tokens, enforce_json, prefill_json, '
            . 'api_badge_id, json_schema, temperature, service) '
            . "SELECT 'deepseek/deepseek-v4-pro', "
            . "'{\"extra_parameters\": [], \"disable_streaming\": false, \"remove_action_prompt\": false, "
            . "\"extra_parameters_enabled\": true}'::jsonb, "
            . "'" . self::OPENROUTER . "', 'deepseek/deepseek-v4-pro', 'deepinfra/fp8', '" . self::DRIVER . "', "
            . '1, 500, 0, 0, '
            . 'COALESCE((SELECT id FROM public.core_api_badge WHERE id = 1), (SELECT MIN(id) FROM public.core_api_badge)), '
            . "0, 1, 'openrouter' "
            . 'WHERE NOT EXISTS (SELECT 1 FROM public.core_llm_connector WHERE ' . $this->match('deepseek/deepseek-v4-pro', self::OPENROUTER) . ')'
        );

        foreach ([
            'dialogue.connector.standard' => ['deepseek/deepseek-v4-flash', self::OPENROUTER],
            'dialogue.connector.fast' => ['google/gemini-3.1-flash-lite', self::OPENROUTER],
            'dialogue.connector.powerful' => ['z-ai/glm-5.2', self::OPENROUTER],
            'dialogue.connector.experimental' => ['deepseek/deepseek-v4-pro', self::OPENROUTER],
            'llm.director_connector_id' => ['deepseek/deepseek-v4-flash', self::OPENROUTER],
            'llm.background.small_connector_id' => ['google/gemini-3.1-flash-lite', self::OPENROUTER],
            'llm.background.large_connector_id' => ['deepseek/deepseek-v4-pro', self::OPENROUTER],
            'llm.decisions_connector_id' => ['typesafe/jev-1.13', self::DECISIONS],
        ] as $key => [$model, $url]) {
            $this->addSql(
                'INSERT INTO public.core_config_setting (config_key, config_value) '
                . "SELECT '{$key}', to_jsonb(id) FROM public.core_llm_connector WHERE " . $this->match($model, $url) . ' '
                . 'ORDER BY id LIMIT 1 ON CONFLICT (config_key) DO NOTHING'
            );
        }

        // The seeded audio.cpp row stores form descriptors. A fresh database needs the text model and format the driver reads.
        $this->addSql(
            'UPDATE public.core_tts_connector SET metadata = '
            . "'{\"model\":\"pocket-tts\",\"api_format\":\"audio_cpp\",\"language\":\"en\","
            . "\"voicelogic\":\"voicetype\",\"fallback_male\":\"malenord\","
            . "\"fallback_female\":\"femalenord\",\"use_omnivoice\":false}'::jsonb "
            . 'WHERE ' . $this->audioCppDescriptor()
        );
        $this->addSql(
            'INSERT INTO public.core_config_setting (config_key, config_value) '
            . "SELECT 'tts.npc_connector_id', to_jsonb(id) FROM public.core_tts_connector WHERE " . $this->audioCpp() . ' '
            . 'ORDER BY id LIMIT 1 ON CONFLICT (config_key) DO NOTHING'
        );

        // Gemini 2.5 Flash for vision. No badge is stored, so the row holds no secret.
        $this->addSql(
            'INSERT INTO public.core_itt_connector (driver, label, metadata, api_badge_id, url) '
            . "SELECT 'openrouter', 'Gemini 2.5 Flash', '{\"model\":\"" . self::ITT_MODEL . "\"}'::jsonb, NULL, '" . self::OPENROUTER . "' "
            . 'WHERE NOT EXISTS (SELECT 1 FROM public.core_itt_connector WHERE ' . $this->itt() . ')'
        );
        $this->addSql(
            'INSERT INTO public.core_config_setting (config_key, config_value) '
            . "SELECT 'vision.connector_id', to_jsonb(id) FROM public.core_itt_connector WHERE " . $this->itt() . ' '
            . 'ORDER BY id LIMIT 1 ON CONFLICT (config_key) DO NOTHING'
        );

        // Only new installs get the pending flag. Upgrades have already run this seed.
        // Speech input is chosen later, after core_stt_connector exists.
        $this->addSql(
            'INSERT INTO public.core_config_setting (config_key, config_value) VALUES '
            . "('internal.quickstart.pending', 'true'::jsonb), "
            . "('dialogue.connector.global_only', 'true'::jsonb), "
            . "('bgl.llm_enabled', 'false'::jsonb) "
            . 'ON CONFLICT (config_key) DO NOTHING'
        );
    }

    /**
     * Removes the fresh rows while they still hold the seeded values, and restores the decision router alias.
     */
    public function down(Schema $schema): void
    {
        $this->addSql("DELETE FROM public.core_config_setting WHERE config_key = 'internal.quickstart.pending'");
        foreach ([
            'dialogue.connector.standard' => ['deepseek/deepseek-v4-flash', self::OPENROUTER],
            'dialogue.connector.fast' => ['google/gemini-3.1-flash-lite', self::OPENROUTER],
            'dialogue.connector.powerful' => ['z-ai/glm-5.2', self::OPENROUTER],
            'dialogue.connector.experimental' => ['deepseek/deepseek-v4-pro', self::OPENROUTER],
            'llm.director_connector_id' => ['deepseek/deepseek-v4-flash', self::OPENROUTER],
            'llm.background.small_connector_id' => ['google/gemini-3.1-flash-lite', self::OPENROUTER],
            'llm.background.large_connector_id' => ['deepseek/deepseek-v4-pro', self::OPENROUTER],
            'llm.decisions_connector_id' => ['typesafe/jev-1.13', self::DECISIONS],
        ] as $key => [$model, $url]) {
            $this->addSql(
                "DELETE FROM public.core_config_setting WHERE config_key = '{$key}' "
                . 'AND config_value IN (SELECT to_jsonb(id) FROM public.core_llm_connector WHERE ' . $this->match($model, $url) . ')'
            );
        }
        $fresh = "EXISTS (SELECT 1 FROM public.core_config_setting WHERE config_key = 'dialogue.connector.global_only' "
            . "AND config_value = 'true'::jsonb)";
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'tts.npc_connector_id' AND {$fresh} "
            . 'AND config_value IN (SELECT to_jsonb(id) FROM public.core_tts_connector WHERE ' . $this->audioCpp() . ')'
        );
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'vision.connector_id' AND {$fresh} "
            . 'AND config_value IN (SELECT to_jsonb(id) FROM public.core_itt_connector WHERE ' . $this->itt() . ')'
        );
        $this->addSql(
            'DELETE FROM public.core_itt_connector WHERE ' . $this->itt() . " AND {$fresh} "
            . 'AND NOT EXISTS (SELECT 1 FROM public.core_config_setting s WHERE s.config_value = to_jsonb(core_itt_connector.id) '
            . "AND s.config_key LIKE '%connector_id') "
            . 'AND NOT EXISTS (SELECT 1 FROM public.core_profiles p WHERE p.itt_connector_id = core_itt_connector.id)'
        );
        $this->addSql(
            'UPDATE public.core_tts_connector SET metadata = '
            . "'{\"model\":{\"type\":\"string\",\"description\":\"audio.cpp model id. Default: pocket-tts.\"},"
            . "\"language\":\"en\","
            . "\"api_format\":{\"type\":\"select\",\"values\":[\"audio_cpp\",\"legacy\"],"
            . "\"description\":\"PocketTTS API format. Use audio_cpp for the DwemerDistro C++ runtime or legacy for the older Python bridge.\"},"
            . "\"voicelogic\":\"voicetype\",\"fallback_male\":\"malenord\","
            . "\"use_omnivoice\":false,\"fallback_female\":\"femalenord\"}'::jsonb "
            . 'WHERE ' . $this->audioCpp() . " AND {$fresh}"
        );
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'dialogue.connector.global_only' "
            . "AND config_value = 'true'::jsonb"
        );
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'bgl.llm_enabled' AND config_value = 'false'::jsonb"
        );
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'PLAYER_TTS' AND config_value = 'false'::jsonb"
        );
        $this->addSql(
            'DELETE FROM public.core_llm_connector WHERE ' . $this->match('deepseek/deepseek-v4-pro', self::OPENROUTER) . ' '
            . 'AND NOT EXISTS (SELECT 1 FROM public.core_config_setting s WHERE s.config_value = to_jsonb(core_llm_connector.id) '
            . "AND s.config_key LIKE '%connector_id')"
        );
        $this->addSql(
            'UPDATE public.core_llm_connector SET '
            . "model = 'typesafe/jev-router', url = '" . self::OPENROUTER . "' "
            . "WHERE id = 12 AND driver = '" . self::DRIVER . "' "
            . "AND model = 'typesafe/jev-1.13' AND url = '" . self::DECISIONS . "'"
        );
    }

    /**
     * Matches one OpenRouter connector by driver, exact model and canonical endpoint.
     */
    private function match(string $model, string $url): string
    {
        return "driver = '" . self::DRIVER . "' AND model = '" . $model . "' AND url = '" . $url . "'";
    }

    /** The seeded audio.cpp row while model and api_format are still form descriptors. */
    private function audioCppDescriptor(): string
    {
        return $this->audioCppIdentity()
            . " AND jsonb_typeof(metadata -> 'model') = 'object'"
            . " AND metadata -> 'model' ->> 'description' LIKE 'audio.cpp model id.%'"
            . " AND jsonb_typeof(metadata -> 'api_format') = 'object'";
    }

    /** The audio.cpp row after it stores the text model and format the PocketTTS driver reads. */
    private function audioCpp(): string
    {
        return $this->audioCppIdentity()
            . " AND metadata ->> 'model' = 'pocket-tts'"
            . " AND metadata ->> 'api_format' = 'audio_cpp'";
    }

    /** Label, driver, loopback URL and no badge. Never a bare local id. */
    private function audioCppIdentity(): string
    {
        return "driver = 'pockettts' AND label = 'audio.cpp' AND url = '" . self::AUDIO_CPP_URL . "' AND api_badge_id IS NULL";
    }

    /** OpenRouter Gemini 2.5 Flash with no stored secret. */
    private function itt(): string
    {
        return "driver = 'openrouter' AND url = '" . self::OPENROUTER . "' "
            . "AND metadata ->> 'model' = '" . self::ITT_MODEL . "' AND api_badge_id IS NULL";
    }
}

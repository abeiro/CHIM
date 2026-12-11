<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Seeds the built-in TTS connector configurations.
 */
final class Version20261027163000 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(
            "INSERT INTO public.core_tts_connector "
            . "(id, driver, label, metadata, api_badge_id, url, voice_field) VALUES "
            . "(1, 'xtts-fastapi', 'ddistro xtts', "
            . "'{\"language\":\"en\",\"voicelogic\":\"voicetype\","
            . "\"fallback_male\":\"malenord\",\"use_omnivoice\":false,"
            . "\"fallback_female\":\"femalenord\","
            . "\"PARALINGUISTIC_TAGS_LIST\":\"[clear throat],[sigh],[shush],[cough],[groan],[sniff],[gasp],[chuckle],[laugh]\","
            . "\"PARALINGUISTIC_TAGS_PROMPT\":\"\","
            . "\"PARALINGUISTIC_TAGS_ENABLED\":false}'::jsonb, "
            . "NULL, 'http://127.0.0.1:8020', 'voiceid'), "
            . "(3, 'pockettts', 'PocketTTS', "
            . "'{\"model\":{\"type\":\"string\",\"description\":\"audio.cpp model id. Default: pocket-tts.\"},"
            . "\"language\":\"en\","
            . "\"api_format\":{\"type\":\"select\",\"values\":[\"audio_cpp\",\"legacy\"],"
            . "\"description\":\"PocketTTS API format. Use audio_cpp for the DwemerDistro C++ runtime or legacy for the older Python bridge.\"},"
            . "\"voicelogic\":\"voicetype\",\"fallback_male\":\"malenord\","
            . "\"fallback_female\":\"femalenord\"}'::jsonb, "
            . "NULL, 'http://127.0.0.1:8020', 'voiceid'), "
            . "(4, 'pockettts', 'audio.cpp', "
            . "'{\"model\":{\"type\":\"string\",\"description\":\"audio.cpp model id. Default: pocket-tts.\"},"
            . "\"language\":\"en\","
            . "\"api_format\":{\"type\":\"select\",\"values\":[\"audio_cpp\",\"legacy\"],"
            . "\"description\":\"PocketTTS API format. Use audio_cpp for the DwemerDistro C++ runtime or legacy for the older Python bridge.\"},"
            . "\"voicelogic\":\"voicetype\",\"fallback_male\":\"malenord\","
            . "\"use_omnivoice\":false,\"fallback_female\":\"femalenord\"}'::jsonb, "
            . "NULL, 'http://127.0.0.1:8086', 'voiceid'), "
            . "(5, 'omnivoice', 'OmniVoice Default', "
            . "'{\"language\":\"en\",\"voicelogic\":\"voicetype\","
            . "\"fallback_male\":\"malenord\",\"fallback_female\":\"femalenord\"}'::jsonb, "
            . "NULL, 'http://127.0.0.1:8021', 'voiceid'), "
            . "(6, 'deepgram', 'Deepgram', "
            . "'{\"bitrate\":32000,\"fallback_male\":\"aura-2-draco-en\","
            . "\"fallback_female\":\"femalenord\"}'::jsonb, "
            . "(SELECT CASE WHEN EXISTS ("
            . "SELECT 1 FROM public.core_api_badge WHERE id = 5"
            . ") THEN 5 ELSE NULL END), NULL, 'model') "
            . "ON CONFLICT (id) DO UPDATE SET "
            . "driver = EXCLUDED.driver, label = EXCLUDED.label, "
            . "metadata = EXCLUDED.metadata, api_badge_id = EXCLUDED.api_badge_id, "
            . "url = EXCLUDED.url, voice_field = EXCLUDED.voice_field"
        );

        $this->addSql(
            "SELECT setval("
            . "pg_get_serial_sequence('public.core_tts_connector', 'id'), "
            . "GREATEST((SELECT MAX(id) FROM public.core_tts_connector), 1), true)"
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql(
            'DELETE FROM public.core_tts_connector WHERE id IN (1, 3, 4, 5, 6)'
        );
    }
}

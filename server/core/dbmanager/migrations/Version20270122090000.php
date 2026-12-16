<?php

/**
 * Gives a new install a dialogue backup model, Background Life model work and a music connector.
 *
 * It writes only while internal.quickstart.pending is stored, so an install that already finished or skipped
 * Quickstart keeps its choices. The backup is the OpenRouter Gemini 3.1 Flash Lite connector, music is the seeded
 * Suno preset, and the fresh seed's bgl.llm_enabled false row is removed so the registry default (on) applies.
 * A choice already stored, including Off, stays.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270122090000 extends AbstractMigration {
    private const FRESH = "EXISTS (SELECT 1 FROM public.core_config_setting WHERE config_key = 'internal.quickstart.pending')";
    private const FALLBACK = "driver = 'openrouterjson' AND model = 'google/gemini-3.1-flash-lite' "
        . "AND url = 'https://openrouter.ai/api/v1/chat/completions'";
    private const SUNO = "driver = 'suno' AND label = 'Suno'";

    /** Describe the defaults in server status. */
    public function getDescription(): string {
        return 'Default a new install to a dialogue backup model, Background Life model work and Suno music';
    }

    /** Store the new-install choices once, matched by connector identity rather than a local id. */
    public function up(Schema $schema): void {
        $fresh = self::FRESH;
        $this->addSql(
            "INSERT INTO public.core_config_setting (config_key, config_value) "
            . "SELECT 'llm.dialogue_fallback_connector_id', to_jsonb(id) FROM public.core_llm_connector "
            . 'WHERE ' . self::FALLBACK . " AND {$fresh} ORDER BY id LIMIT 1 ON CONFLICT (config_key) DO NOTHING"
        );
        $this->addSql(
            "INSERT INTO public.core_config_setting (config_key, config_value) "
            . "SELECT 'music.connector_id', to_jsonb(id) FROM public.core_music_connector "
            . 'WHERE ' . self::SUNO . " AND {$fresh} ORDER BY id LIMIT 1 ON CONFLICT (config_key) DO NOTHING"
        );
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'bgl.llm_enabled' "
            . "AND config_value = 'false'::jsonb AND {$fresh}"
        );
    }

    /** Remove the new-install choices while they still hold the seeded values. */
    public function down(Schema $schema): void {
        $fresh = self::FRESH;
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'llm.dialogue_fallback_connector_id' AND {$fresh} "
            . 'AND config_value IN (SELECT to_jsonb(id) FROM public.core_llm_connector WHERE ' . self::FALLBACK . ')'
        );
        $this->addSql(
            "DELETE FROM public.core_config_setting WHERE config_key = 'music.connector_id' AND {$fresh} "
            . 'AND config_value IN (SELECT to_jsonb(id) FROM public.core_music_connector WHERE ' . self::SUNO . ')'
        );
        $this->addSql(
            "INSERT INTO public.core_config_setting (config_key, config_value) "
            . "SELECT 'bgl.llm_enabled', 'false'::jsonb WHERE {$fresh} ON CONFLICT (config_key) DO NOTHING"
        );
    }
}

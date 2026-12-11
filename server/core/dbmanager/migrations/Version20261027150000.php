<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Creates the plugin, connector, profile, NPC, and NPC actor tables.
 */
final class Version20261027150000 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_plugins ('
            . 'canonical_name TEXT NOT NULL, '
            . 'reported_name TEXT NOT NULL, '
            . 'is_light BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'compile_index INTEGER NOT NULL DEFAULT 0, '
            . 'small_file_compile_index INTEGER NOT NULL DEFAULT 0, '
            . 'partial_index INTEGER NOT NULL DEFAULT 0, '
            . 'formid_prefix TEXT NOT NULL DEFAULT \'\', '
            . 'updated_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (canonical_name)'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_tts_connector ('
            . 'id SERIAL NOT NULL, driver TEXT DEFAULT NULL, label TEXT DEFAULT NULL, '
            . 'metadata JSONB DEFAULT NULL, api_badge_id INTEGER DEFAULT NULL, '
            . 'url TEXT DEFAULT NULL, voice_field TEXT DEFAULT NULL, PRIMARY KEY (id), '
            . 'CONSTRAINT core_tts_connector_api_badge_fk FOREIGN KEY (api_badge_id) '
            . 'REFERENCES public.core_api_badge (id) ON DELETE SET NULL'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_llm_connector ('
            . 'id SERIAL NOT NULL, label TEXT DEFAULT NULL, metadata JSONB DEFAULT NULL, '
            . 'url TEXT DEFAULT NULL, model TEXT DEFAULT NULL, provider TEXT DEFAULT NULL, '
            . 'driver TEXT DEFAULT NULL, reasoning_model INTEGER DEFAULT NULL, '
            . 'max_tokens INTEGER DEFAULT NULL, enforce_json INTEGER NOT NULL DEFAULT 1, '
            . 'prefill_json INTEGER NOT NULL DEFAULT 0, api_badge_id INTEGER DEFAULT NULL, '
            . 'json_schema INTEGER DEFAULT NULL, temperature NUMERIC DEFAULT NULL, '
            . 'presence_penalty NUMERIC DEFAULT NULL, frequency_penalty NUMERIC DEFAULT NULL, '
            . 'repetition_penalty NUMERIC DEFAULT NULL, top_p NUMERIC DEFAULT NULL, '
            . 'top_k INTEGER DEFAULT NULL, min_p NUMERIC DEFAULT NULL, top_a NUMERIC DEFAULT NULL, '
            . 'service TEXT DEFAULT NULL, PRIMARY KEY (id), '
            . 'CONSTRAINT core_llm_connector_api_badge_fk FOREIGN KEY (api_badge_id) '
            . 'REFERENCES public.core_api_badge (id) ON DELETE SET NULL'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_itt_connector ('
            . 'id SERIAL NOT NULL, driver TEXT DEFAULT NULL, label TEXT DEFAULT NULL, '
            . 'metadata JSONB DEFAULT NULL, api_badge_id INTEGER DEFAULT NULL, '
            . 'url TEXT DEFAULT NULL, PRIMARY KEY (id), '
            . 'CONSTRAINT core_itt_connector_api_badge_fk FOREIGN KEY (api_badge_id) '
            . 'REFERENCES public.core_api_badge (id) ON DELETE SET NULL'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_profiles ('
            . 'id SERIAL NOT NULL, label TEXT DEFAULT NULL, default_npc TEXT DEFAULT NULL, '
            . 'default_narrator TEXT DEFAULT NULL, tts_connector_id INTEGER DEFAULT NULL, '
            . 'itt_connector_id INTEGER DEFAULT NULL, llm_primary_id INTEGER DEFAULT NULL, '
            . 'llm_secondary_id INTEGER DEFAULT NULL, llm_tertiary_id INTEGER DEFAULT NULL, '
            . 'llm_quaternary_id INTEGER DEFAULT NULL, llm_formatter_id INTEGER DEFAULT NULL, '
            . 'llm_fallback_id INTEGER DEFAULT NULL, metadata JSONB DEFAULT NULL, '
            . 'diary_connector_id INTEGER DEFAULT NULL, slot INTEGER DEFAULT NULL, '
            . 'prompt TEXT DEFAULT NULL, PRIMARY KEY (id), '
            . 'CONSTRAINT core_profiles_tts_fk FOREIGN KEY (tts_connector_id) '
            . 'REFERENCES public.core_tts_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_itt_fk FOREIGN KEY (itt_connector_id) '
            . 'REFERENCES public.core_itt_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_llm_primary_fk FOREIGN KEY (llm_primary_id) '
            . 'REFERENCES public.core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_llm_secondary_fk FOREIGN KEY (llm_secondary_id) '
            . 'REFERENCES public.core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_llm_tertiary_fk FOREIGN KEY (llm_tertiary_id) '
            . 'REFERENCES public.core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_llm_quaternary_fk FOREIGN KEY (llm_quaternary_id) '
            . 'REFERENCES public.core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_llm_formatter_fk FOREIGN KEY (llm_formatter_id) '
            . 'REFERENCES public.core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_llm_fallback_fk FOREIGN KEY (llm_fallback_id) '
            . 'REFERENCES public.core_llm_connector (id) ON DELETE SET NULL, '
            . 'CONSTRAINT core_profiles_diary_fk FOREIGN KEY (diary_connector_id) '
            . 'REFERENCES public.core_llm_connector (id) ON DELETE SET NULL'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_npc ('
            . 'id SERIAL NOT NULL, character_id INTEGER NOT NULL, canonical_name TEXT NOT NULL, '
            . 'npc_favorite INTEGER NOT NULL DEFAULT 0, lock_profile INTEGER NOT NULL DEFAULT 0, '
            . 'prompt_head TEXT DEFAULT NULL, npc_static_bio TEXT DEFAULT NULL, '
            . 'oghma_knowledge_tags TEXT DEFAULT NULL, emote_moods TEXT DEFAULT NULL, '
            . 'personality TEXT DEFAULT NULL, relationships TEXT DEFAULT NULL, '
            . 'occupation TEXT DEFAULT NULL, appearance TEXT DEFAULT NULL, skills TEXT DEFAULT NULL, '
            . 'speechstyle TEXT DEFAULT NULL, goals TEXT DEFAULT NULL, voiceid TEXT DEFAULT NULL, '
            . 'profile_id INTEGER DEFAULT NULL, dynamic_profile INTEGER DEFAULT NULL, '
            . 'gamets_last_updated NUMERIC DEFAULT NULL, core TEXT DEFAULT NULL, base TEXT DEFAULT NULL, '
            . 'tags TEXT DEFAULT NULL, metadata JSONB DEFAULT NULL, extended_data JSONB DEFAULT NULL, '
            . 'plugin_extended_data JSONB DEFAULT NULL, PRIMARY KEY (id), '
            . 'CONSTRAINT core_npc_profile_fk FOREIGN KEY (profile_id) '
            . 'REFERENCES public.core_profiles (id) ON DELETE SET NULL'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_npc_actor ('
            . 'character_id INTEGER NOT NULL, baseid VARCHAR(16) NOT NULL, '
            . 'plugin TEXT NOT NULL, name TEXT DEFAULT NULL, gender TEXT DEFAULT NULL, '
            . 'race TEXT DEFAULT NULL, PRIMARY KEY (character_id, baseid, plugin), '
            . 'CONSTRAINT core_npc_actor_plugin_fk FOREIGN KEY (plugin) '
            . 'REFERENCES public.core_plugins (canonical_name) ON DELETE CASCADE'
            . ')'
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_npc_actor');
        $this->addSql('DROP TABLE public.core_npc');
        $this->addSql('DROP TABLE public.core_profiles');
        $this->addSql('DROP TABLE public.core_itt_connector');
        $this->addSql('DROP TABLE public.core_llm_connector');
        $this->addSql('DROP TABLE public.core_tts_connector');
        $this->addSql('DROP TABLE public.core_plugins');
    }
}

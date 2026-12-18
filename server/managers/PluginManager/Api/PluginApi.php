<?php

/**
 * The version of the plugin API that this chim provides, and what it offers by name.
 *
 * The version follows SemVer: a minor release only adds hooks, fields or
 * services; anything that breaks an existing plugin needs a new major.
 * A plugin's "api" range in plugin.json is checked against VERSION.
 * The version changes once per planned release, never per change.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api;

final class PluginApi
{
    // 1.0.0 is the first release: PHP hooks and services, content files (lore, bios, world rules, prompt fragments,
    // actions, asks, narrators, NPC scripts and triggers), assistant plugin drafts and game API level 1.
    public const VERSION = '1.0.0';

    // A plugin id: lowercase letters and digits in words joined by single hyphens, such as "shrine-blessings".
    public const ID_PATTERN = '/\A[a-z][a-z0-9]*(?:-[a-z0-9]+)*\z/';
    // The longest id, so "plugin_<id>__" plus a table name stays within PostgreSQL's 63-byte names.
    public const MAX_ID_LENGTH = 40;
    // PostgreSQL cuts longer names silently, so table() refuses them instead.
    public const MAX_TABLE_NAME_BYTES = 63;

    // What this API version offers, by name, for GET /api/v1/health and tests; not a list modders need.
    public const CAPABILITIES = [
        // Prompt and reply.
        'prompt_sections',
        'context_sections_filter',
        'turn_kind',
        'forced_reply_fields',
        'hide_actions',
        'turn_emotions',
        'enforce_actions',
        'request_skip',
        'retarget_player_line',
        'unprompted_decide',
        // Data.
        'settings',
        'secret_settings',
        'global_store',
        'save_store',
        'npc_data',
        'own_tables',
        'content_packs',
        'world_rules',
        'prompt_fragments',
        'content_narrators',
        'content_scripts',
        'script_powers',
        'trigger_events',
        'memories',
        'memory_remove',
        'event_tags',
        // Actions.
        'actions',
        'rechat_content_actions',
        'game_actions',
        'action_follow_up',
        'later_action_results',
        'core_action_completed',
        // Game.
        'game_push',
        'start_turn',
        'turn_length',
        'turn_ids',
        'turn_requested',
        'turn_completed',
        'forced_listener_id',
        'fixed_line',
        'interrupt',
        'give_letter',
        'director_scene',
        'overrides',
        'actor_state',
        'game_route_bridge',
        'content_asks',
        // Events.
        'event_types',
        'event_text_templates',
        'derived_event_switches',
        'dialogue_line_spoken',
        'save_events',
        'playthrough_events',
        'core_happenings',
        'game_events',
        // Core reads and writes.
        'core_read',
        'core_write',
        'player_state',
        'nearby_actors',
        'location_place',
        // Models and voices.
        'llm_chat',
        'tts_call',
        'voice_params',
        // Routes, page and workers.
        'routes',
        'web_page',
        'assets',
        'workers',
        'persistent_workers',
        'wake_worker',
        'services',
        'suggests',
        'game_api_level',
        // Tooling.
        'manifest_schema',
        'dev_links',
        'hook_check',
        'sync_removed',
        'plugin_problems',
        'plugin_drafts',
    ];

    /**
     * Returns the prefix every table of a plugin starts with: "plugin_", the id in snake_case, and "__".
     *
     * Ids never hold two hyphens in a row, so the double underscore ends the id: "shrine" owns plugin_shrine__*,
     * which never matches plugin_shrine_blessings__* of "shrine-blessings".
     */
    public static function tablePrefix(string $pluginId): string
    {
        return 'plugin_' . str_replace('-', '_', $pluginId) . '__';
    }
}

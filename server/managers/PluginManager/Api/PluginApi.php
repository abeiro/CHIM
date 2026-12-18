<?php

/**
 * The version of the plugin API that this chim provides, and what it offers by name.
 *
 * The version follows SemVer: a minor release only adds hooks, fields or
 * services; anything that breaks an existing plugin needs a new major.
 * A plugin's "api" range in plugin.json is checked against VERSION.
 * From 2.0.0 the version changes once per planned round, never per change.
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api;

final class PluginApi
{
    // 2.0.0 is a clean cutover with one way per job; plugins written for 1.x need porting.
    // 2.1.0 adds event type text templates, content.prompt_fragments and content-only plugin drafts the assistant
    // builds (/api/v1/plugins/drafts), content.narrators, content actions on Rechat, memories()->remove(), hooks
    // for core's own happenings, the manifest's "game_events" and content.scripts with content.triggers (saved NPC
    // scripts and the triggers that start them), content.asks and the Papyrus CallRoute and Ask (game API level 4).
    public const VERSION = '2.1.0';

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
     * Returns the prefix every table of a plugin starts with: "plugin_", the id in snake_case, and "_".
     */
    public static function tablePrefix(string $pluginId): string
    {
        return 'plugin_' . str_replace('-', '_', $pluginId) . '_';
    }
}

<?php

/**
 * The services a plugin may use. Everything it touches is scoped to its own id.
 *
 * This is the only door from a plugin into chevo: plugins do not use
 * DAOs, chevo's EntityManager or global variables. The data services
 * (npcData, globalStore, saveStore, database) connect to the database when first used, so
 * they belong in handlers, never in register().
 *
 * Where data lives, one place per job: setting() for what the user chooses, globalStore() for values that ignore
 * saves, saveStore() for values that follow the active playthrough's saves and loads, npcData() for per-NPC values
 * that follow saves, and database() for big or relational data in the plugin's own tables (rewind those yourself
 * on save.loaded).
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager\Api;

use Chevo\Managers\PluginManager\Api\Core\CoreService;

interface PluginContext
{
    /**
     * Returns the plugin id from plugin.json.
     */
    public function id(): string;

    /**
     * Returns the installed version of the plugin.
     */
    public function version(): string;

    /**
     * Returns a setting declared in plugin.json: the saved value, or the declared default.
     *
     * @throws \InvalidArgumentException When the manifest does not declare the setting.
     */
    public function setting(string $name): mixed;

    /**
     * Writes a line to the application log, marked with the plugin id.
     *
     * @param int $level One of Chevo\Lib\Logger::ERROR, INFO or DEBUG.
     */
    public function log(int $level, string $message): void;

    /**
     * Returns this plugin's entry of an NPC's core_npc.plugins_data, or [] when it has none.
     *
     * The entry is part of the NPC row, so saves copy it and loading a save
     * restores it.
     *
     * @return array<string, mixed>
     */
    public function npcData(int $characterId): array;

    /**
     * Replaces this plugin's entry of an NPC's plugins_data; [] removes it. Other plugins' entries never change.
     *
     * Returns false when the NPC is missing or a save or load invalidated the last read.
     * A deferred event for an inactive playthrough also returns false. Refresh
     * npcData before retrying a stale read.
     *
     * @param array<string, mixed> $data At most 64 KB once encoded as JSON.
     * @throws \InvalidArgumentException When the data is too large or cannot be encoded as JSON.
     */
    public function setNpcData(int $characterId, array $data): bool;

    /**
     * Returns this plugin's global key/value store: one set of values for every playthrough, never rewound by a load.
     */
    public function globalStore(): PluginStore;

    /**
     * Returns this plugin's save-aware key/value store: it follows the active playthrough's saves and loads.
     *
     * Each write is stamped with the active playthrough and its current game
     * time. Loading an older save rewinds the store to the values it had at
     * that point, and another playthrough sees only its own values. Before a
     * save is loaded, reads return the default and set() throws \LogicException.
     */
    public function saveStore(): PluginStore;

    /**
     * Returns access to this plugin's own plugin_ tables, created by the SQL files in its migrations/ folder.
     */
    public function database(): PluginDatabase;

    /**
     * Returns the helpers that read and write chevo's own data for the active playthrough (API 1.5).
     */
    public function core(): CoreService;

    /**
     * Returns the service that calls the user's chat connectors (API 1.5).
     *
     */
    public function llm(): LlmService;

    /**
     * Returns the service that talks to the running game: notify, startTurn, director, runAction, mod events,
     * overrides, say(), interrupt() and giveLetter().
     */
    public function game(): GameService;

    /**
     * Returns the service that voices lines with the user's TTS connectors (API 1.8).
     *
     */
    public function tts(): TtsService;

    /**
     * Asks the worker supervisor to run one of this plugin's workers soon (API 1.8), for example after a route
     * stored new work. Returns false when the signal could not be written; the worker then runs on its usual plan.
     *
     * @throws \InvalidArgumentException When the worker has no entry in the manifest "workers" object.
     */
    public function wakeWorker(string $name): bool;

    /**
     * Returns the object another plugin offers under $name with PluginRegistrar::service() (API 1.8).
     *
     * $pluginId must be listed in this plugin's "requires" or (API 1.14) "suggests". Null when that plugin is
     * not enabled, offers no such service, or is a suggested one outside the suggested version range. Call it in
     * handlers, never in register().
     *
     * @throws \InvalidArgumentException When $pluginId is in neither "requires" nor "suggests".
     */
    public function service(string $pluginId, string $name): ?object;
}

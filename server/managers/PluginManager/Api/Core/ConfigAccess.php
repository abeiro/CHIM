<?php

/**
 * core()->config(): reads a short list of chim's Global settings, and turns a few safe ones on or off.
 *
 * A plugin's own settings stay in its manifest; read them with $context->setting(). Values set here are put back
 * when the plugin is uninstalled, unless the user or another plugin changed them since.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Core;

use Chim\Core\DbManager\Dao\PluginDataDAO;
use Chim\Core\DbManager\Database;
use Chim\Core\Entities\System\ConfigSetting;
use Chim\Lib\Logger;
use Chim\Managers\ConfigManager\ConfigManager;
use DateTimeImmutable;
use DateTimeZone;
use InvalidArgumentException;
use Throwable;

final class ConfigAccess
{
    // The Global switches set() may change: ones a scene or a mode plausibly turns off for a while, never models, keys or costs.
    public const WRITABLE = [
        ConfigManager::PLAYER_SPECTATOR,
        'conversations.enabled',
        ConfigManager::INTERACT_ENABLED,
        ConfigManager::BOOK_COMMENTS_ENABLED,
    ];

    // The Global settings get() reads: the writable ones, and switches a plugin may want to respect.
    public const READABLE = [
        ...self::WRITABLE,
        ConfigManager::PLAYER_AUTO_CHAT,
        ConfigManager::DECISIONS_ENABLED,
        ConfigManager::OGHMA_ENABLED,
        ConfigManager::DIALOGUE_PRIVATE_THOUGHTS_ENABLED,
    ];

    private const MAX_REASON_LENGTH = 200;
    // core_plugin_change.kind of a setting change.
    private const CHANGE_KIND = 'config';

    /**
     * Keeps the plugin the changes are made for.
     *
     * @internal Built by core(); plugins never create it.
     */
    public function __construct(private readonly string $pluginId)
    {
    }

    /**
     * Returns the Global value of one READABLE setting: the stored value, or its default.
     *
     * @throws InvalidArgumentException When the key is not in READABLE.
     */
    public function get(string $key): mixed
    {
        if (!in_array($key, self::READABLE, true)) {
            throw new InvalidArgumentException("'{$key}' is not a setting plugins can read. See ConfigAccess::READABLE.");
        }
        Database::boot();

        return (new ConfigManager())->get($key);
    }

    /**
     * Turns one WRITABLE switch on or off at Global level and returns the stored value.
     *
     * The value before the plugin's first change is kept. Uninstalling the plugin puts it back, unless the setting no
     * longer holds the value this plugin set. The reason goes to the plugin's log.
     *
     * @throws InvalidArgumentException When the key is not in WRITABLE, or the reason is empty or too long.
     */
    public function set(string $key, bool $value, string $reason): bool
    {
        if (!in_array($key, self::WRITABLE, true)) {
            throw new InvalidArgumentException("'{$key}' is not a setting plugins can change. See ConfigAccess::WRITABLE.");
        }
        $reason = trim($reason);
        if ($reason === '' || mb_strlen($reason) > self::MAX_REASON_LENGTH) {
            throw new InvalidArgumentException('Give a reason of 1 to ' . self::MAX_REASON_LENGTH . ' characters.');
        }
        Database::boot();
        // The setting and its change record commit together, so uninstall always knows what to put back.
        PluginDataDAO::transactional(function () use ($key, $value): void {
            $stored = ConfigSetting::readValues([$key]);
            (new ConfigManager())->set($key, $value);
            PluginDataDAO::recordChange($this->pluginId, self::CHANGE_KIND, $key,
                ['present' => array_key_exists($key, $stored), 'value' => $stored[$key] ?? null], ['set' => $value],
                new DateTimeImmutable('now', new DateTimeZone('UTC')));
        });
        Logger::log(Logger::INFO, 'Plugin:' . $this->pluginId, "Setting {$key} set to " . ($value ? 'on' : 'off') . ": {$reason}");

        return $value;
    }

    /**
     * Puts back the settings a plugin changed, each that still holds the plugin's value, and forgets the changes.
     *
     * A setting another installed plugin changed after this one keeps that plugin's value. When that plugin's change
     * started from this plugin's value, it takes over this plugin's original, so removing it later puts back the
     * value from before both.
     *
     * @internal Run by PluginManager::uninstall().
     */
    public static function undoAll(string $pluginId): void
    {
        Database::boot();
        foreach (PluginDataDAO::changes($pluginId, self::CHANGE_KIND) as $change) {
            $key = $change['target'];
            $value = $change['value'];
            $stored = ConfigSetting::readValues([$key]);
            $later = PluginDataDAO::laterChange($pluginId, self::CHANGE_KIND, $key);
            try {
                if ($later !== null) {
                    if (($later['value']['present'] ?? false) === true && ($later['value']['value'] ?? null) === ($value['set'] ?? null)) {
                        PluginDataDAO::recordChange($later['plugin_id'], self::CHANGE_KIND, $key, [],
                            ['present' => $value['present'] ?? false, 'value' => $value['value'] ?? null],
                            new DateTimeImmutable('now', new DateTimeZone('UTC')));
                    }
                    Logger::log(Logger::INFO, 'Plugins', "Plugin '{$pluginId}' removed: setting {$key} kept as plugin '{$later['plugin_id']}' set it.");
                } elseif (array_key_exists($key, $stored) && $stored[$key] === ($value['set'] ?? null)) {
                    (new ConfigManager())->set($key, $value['value'] ?? null, null, ($value['present'] ?? false) === true);
                    Logger::log(Logger::INFO, 'Plugins', "Plugin '{$pluginId}' removed: setting {$key} put back.");
                } else {
                    Logger::log(Logger::INFO, 'Plugins', "Plugin '{$pluginId}' removed: setting {$key} changed since, kept as it is.");
                }
            } catch (Throwable $error) {
                Logger::log(Logger::ERROR, 'Plugins', "Plugin '{$pluginId}' removed: setting {$key} not put back (" . $error->getMessage() . ').');
            }
            PluginDataDAO::forgetChange($pluginId, self::CHANGE_KIND, $key);
        }
    }
}

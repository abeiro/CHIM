<?php

/**
 * Knows the name of the player's character and writes it in place of the generic words for the player.
 *
 * For now the name is the player_name setting of config/config.inc.php; in
 * the future it will come from the DLL. While it is empty, texts are left as
 * they are and the player is simply called "Player".
 */
declare(strict_types=1);

namespace Chevo\Lib;

final class PlayerName
{
    public const GENERIC_NAME = 'Player';

    private const CONFIG_FILE = __DIR__ . '/../config/config.inc.php';
    // "The player" is how the DLL names the player in its descriptions. A "lute player" is left alone.
    private const GENERIC_WORDS = '/\b(?:[Tt]he player|Player)\b/u';

    private static ?string $configuredName = null;

    /**
     * Returns the configured name, or an empty string when it is not set; the file is read once.
     */
    public static function configured(): string
    {
        if (self::$configuredName === null) {
            $config = is_file(self::CONFIG_FILE) ? require self::CONFIG_FILE : [];
            $name = is_array($config) ? ($config['player_name'] ?? '') : '';
            self::$configuredName = is_string($name) ? trim($name) : '';
        }

        return self::$configuredName;
    }

    /**
     * Sets the name for this process instead of reading the configuration; the tests use it.
     */
    public static function set(string $name): void
    {
        self::$configuredName = trim($name);
    }

    /**
     * Returns the name to show for the player: the configured one, or "Player" when none is set.
     */
    public static function forDisplay(): string
    {
        $name = self::configured();

        return $name === '' ? self::GENERIC_NAME : $name;
    }

    /**
     * Returns the text with the generic words for the player replaced by the configured name.
     */
    public static function substitute(string $text): string
    {
        $name = self::configured();
        if ($name === '') {
            return $text;
        }

        // A callback, so that a name with "$" or "\" is written exactly as it is.
        return preg_replace_callback(self::GENERIC_WORDS, static fn (): string => $name, $text) ?? $text;
    }
}

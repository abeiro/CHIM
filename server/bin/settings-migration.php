<?php

/**
 * Previews the Global → optional profile → character settings migration on the configured database, and reports or rolls it back.
 *
 *   php bin/settings-migration.php status
 *   php bin/settings-migration.php preview > "$HOME/settings-preview.json"
 *   php bin/settings-migration.php apply <preview_digest>
 *   php bin/settings-migration.php rollback
 *
 * Nothing changes until apply is given the preview_digest of a reviewed
 * preview; it is refused when the stored rows changed since. Stop the server
 * and the workers first. The preview holds NPC names, voice IDs and authored
 * guidance: keep it private. See managers/ConfigManager/README.md, "Settings
 * migration". Prints JSON; exits 1 when refused. It runs from a shell only:
 * any other SAPI gets nothing.
 */
declare(strict_types=1);

// Before anything is loaded, and before argv, which a web server may fill from the query string.
if (PHP_SAPI !== 'cli') {
    if (!headers_sent()) {
        http_response_code(404);
    }
    exit(1);
}

use Chevo\Core\DbManager\Database;
use Chevo\Managers\ConfigManager\SettingsMigration;
use Chevo\Managers\ConfigManager\SettingsProjection;

require __DIR__ . '/../vendor/autoload.php';

$command = $argv[1] ?? '';
if (!in_array($command, ['status', 'preview', 'apply', 'rollback'], true) || ($command === 'apply') !== isset($argv[2])) {
    fwrite(STDERR, "Usage: php bin/settings-migration.php status | preview | apply <preview_digest> | rollback\n");
    exit(2);
}

Database::boot();
$connection = Database::getEntityManager()->getConnection();
$migration = new SettingsMigration($connection);
$result = match ($command) {
    'status' => $migration->status(),
    'preview' => SettingsProjection::preview($connection),
    'apply' => $migration->apply($argv[2]),
    'rollback' => $migration->rollback(),
};

echo json_encode($result, JSON_THROW_ON_ERROR | JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE), PHP_EOL;
exit(($result['outcome'] ?? null) === SettingsMigration::REFUSED ? 1 : 0);

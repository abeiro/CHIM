<?php

/**
 * The Blessings page at /ui/plugin/shrine-blessings/web/: prayers and blessings in the active playthrough, newest
 * first, then the plugin's settings form.
 *
 * chevo runs this file with $web (PluginWebRequest) and $context (the plugin's context, as its routes get), and puts
 * what it prints inside its page shell, under the page head, because the manifest "page" has the default frame
 * "shell". The plugin's own classes are loaded, so it reuses ShrineBlessingsPlugin::recent().
 */
declare(strict_types=1);

use Chevo\Managers\PluginManager\Api\PluginContext;
use Chevo\Managers\PluginManager\Api\PluginWebRequest;
use ShrineBlessings\ShrineBlessingsPlugin;

/** @var PluginWebRequest $web */
/** @var PluginContext $context */

$blessings = ShrineBlessingsPlugin::recent($context, 50);
$h = static fn (string $text): string => htmlspecialchars($text, ENT_QUOTES, 'UTF-8');
?>
<link rel="stylesheet" href="<?= $h($web->baseUrl) ?>style.css">
<section class="shrine-blessings">
    <table>
        <thead><tr><th scope="col">God</th><th scope="col">Given by</th><th scope="col">Game time</th></tr></thead>
        <tbody>
        <?php foreach ($blessings as $row): ?>
            <tr><td><?= $h((string) $row['deity']) ?></td><td><?= $h((string) ($row['granted_by'] ?? 'A shrine')) ?></td><td><?= $h((string) $row['gamets']) ?></td></tr>
        <?php endforeach; ?>
        <?php if ($blessings === []): ?>
            <tr><td colspan="3" class="shrine-blessings__empty">No blessings yet.</td></tr>
        <?php endif; ?>
        </tbody>
    </table>
    <!-- The settings form for plugin.json's "settings"; chevo's script builds it and saves through the settings route. -->
    <section data-chim-settings data-api-base="<?= $h($web->apiBase) ?>"></section>
</section>
<script src="<?= $h($web->uiBase) ?>/assets/plugin-settings.js"></script>

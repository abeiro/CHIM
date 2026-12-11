<?php

/**
 * The class every plugin names as its "entry" in plugin.json.
 *
 * The host creates it the first time one of the plugin's hooks fires and
 * calls register() once per PHP process. register() only declares handlers;
 * it must not read the database, call services or print anything.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager\Api;

interface PluginInterface
{
    /**
     * Declares the plugin's handlers through the registrar.
     */
    public function register(PluginRegistrar $registrar): void;
}

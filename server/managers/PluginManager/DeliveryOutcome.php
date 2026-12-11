<?php

/**
 * What happened when the plugin-events worker handed one deferred event to one plugin.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager;

enum DeliveryOutcome: string
{
    // Every handler of the plugin ran without an error.
    case Delivered = 'delivered';
    // A handler failed; the event is tried again later.
    case Failed = 'failed';
    // The plugin is no longer enabled, no longer declares the hook, or was switched off: the event is dropped.
    case Unavailable = 'unavailable';
}

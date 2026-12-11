<?php

/**
 * core()->narrator(): reads the narrator the player last had selected, so plugins stop hard-coding its name.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager\Api\Core;

use Chevo\Core\DbManager\Database;
use Chevo\Managers\Narrator\NarratorAuthoring;

final class NarratorReader
{
    /** Keeps the core service whose active playthrough every read uses. */
    public function __construct(private readonly CoreService $core)
    {
    }

    /**
     * Returns the name of the narrator the game's last checkpoint selected, else the built-in narrator's name.
     */
    public function name(): string
    {
        $playthrough = $this->core->playthrough();
        if ($playthrough === null) {
            return NarratorAuthoring::DEFAULT_NAME;
        }
        Database::boot();
        $read = NarratorAuthoring::read($playthrough['id']);
        $items = $read['status'] === 200 && is_array($read['body']['items'] ?? null) ? $read['body']['items'] : [];
        $selected = $read['body']['selected_id'] ?? null;
        $fallback = null;
        foreach ($items as $item) {
            $name = $item['settings']['name'] ?? null;
            if (!is_string($name) || trim($name) === '') {
                continue;
            }
            if ($selected !== null && ($item['id'] ?? null) === $selected) {
                return $name;
            }
            if (($item['built_in'] ?? false) === true) {
                $fallback = $name;
            }
        }

        return $fallback ?? NarratorAuthoring::DEFAULT_NAME;
    }
}

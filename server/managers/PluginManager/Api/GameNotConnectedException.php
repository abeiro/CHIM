<?php

/**
 * Thrown by GameService::startTurn() and runAction() when no game is connected to chim (API 1.6).
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api;

use RuntimeException;

final class GameNotConnectedException extends RuntimeException
{
}

<?php

/**
 * Opens HTTP connections for LLM drivers, so tests can replace the network.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Llm\Http;

use Chevo\Drivers\Llm\Exception\DriverRequestException;

interface HttpTransportInterface
{
    /**
     * Starts sending the request and returns a connection that delivers the reply.
     *
     * @throws DriverRequestException When the request cannot be started.
     */
    public function open(HttpRequest $request): HttpConnectionInterface;
}

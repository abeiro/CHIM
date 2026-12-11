<?php

/**
 * Opens real HTTP connections for LLM drivers using cURL.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Llm\Http;

final class CurlTransport implements HttpTransportInterface
{
    /**
     * Starts the request and returns the running connection.
     */
    public function open(HttpRequest $request): HttpConnectionInterface
    {
        return CurlConnection::start($request);
    }
}

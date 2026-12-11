<?php

/**
 * Adds OpenRouter's routing and sampling options to the OpenAI-compatible request.
 */
declare(strict_types=1);

namespace Chevo\Drivers\Llm\Drivers;

use Chevo\Drivers\Llm\Exception\DriverConfigurationException;
use Chevo\Drivers\Llm\LLMRequest;

final class OpenRouterJsonDriver extends OpenAiJsonDriver
{
    private const APPLICATION_TITLE = 'CHIM Evolution';
    // Google models block content at their own default thresholds unless told otherwise.
    private const GOOGLE_SAFETY_CATEGORIES = [
        'HARM_CATEGORY_HARASSMENT',
        'HARM_CATEGORY_HATE_SPEECH',
        'HARM_CATEGORY_SEXUALLY_EXPLICIT',
        'HARM_CATEGORY_DANGEROUS_CONTENT',
    ];

    /**
     * Returns the driver name stored in the connector.
     */
    public function getName(): string
    {
        return 'openrouterjson';
    }

    /**
     * Adds the OpenRouter-only parameters to the common request body.
     *
     * The connector's provider value, such as "deepinfra/fp8", becomes the
     * preferred upstream provider. Reasoning models are asked to leave their
     * reasoning text out of the reply, so it cannot break the JSON output.
     *
     * @param array<int, array{role: string, content: string}> $messages
     * @return array<string, mixed>
     */
    protected function buildRequestBody(LLMRequest $request, array $messages): array
    {
        $body = parent::buildRequestBody($request, $messages);

        $openRouterOptions = array_filter([
            'top_k' => $this->settings->topK,
            'min_p' => $this->settings->minP,
            'top_a' => $this->settings->topA,
            'repetition_penalty' => $this->settings->repetitionPenalty,
        ], static fn (mixed $value): bool => $value !== null);

        $provider = trim((string) $this->settings->provider);
        if ($provider !== '') {
            $openRouterOptions['provider'] = ['order' => [$provider]];
        }

        if ($this->settings->reasoningModel) {
            $openRouterOptions['reasoning'] = ['exclude' => true];
        }

        if (($this->settings->metadata['block_none'] ?? false) === true && $this->isGoogleModel()) {
            $openRouterOptions['safety_settings'] = array_map(
                static fn (string $category): array => ['category' => $category, 'threshold' => 'BLOCK_NONE'],
                self::GOOGLE_SAFETY_CATEGORIES
            );
        }

        $openRouterOptions['usage'] = ['include' => true];

        // Options passed with the request take priority over connector defaults.
        return array_replace($body, array_diff_key($openRouterOptions, $request->options));
    }

    /**
     * Adds the header OpenRouter uses to show which application sent the request.
     *
     * @return array<string, string>
     */
    protected function buildHeaders(LLMRequest $request): array
    {
        return parent::buildHeaders($request) + ['X-Title' => self::APPLICATION_TITLE];
    }

    /**
     * Requires an API key in addition to the common settings, since OpenRouter rejects anonymous requests.
     *
     * @throws DriverConfigurationException
     */
    protected function validateSettings(): void
    {
        parent::validateSettings();

        if ($this->settings->getApiKey() === '') {
            throw new DriverConfigurationException(
                "{$this->settings->describe()} needs an API key; assign an API badge to the connector."
            );
        }
    }

    /**
     * Returns whether the configured model is served by Google.
     */
    private function isGoogleModel(): bool
    {
        return preg_match('/google|gemini/i', $this->settings->model) === 1;
    }
}

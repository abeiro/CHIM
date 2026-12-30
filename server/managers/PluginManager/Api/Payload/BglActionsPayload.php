<?php

/**
 * Filtered by bgl.actions.offer: a moment of a Background Life NPC's life (see BglActionContext) at which the plugin
 * may offer its own actions to the model, next to core's.
 *
 * offer() adds one. The name is what the model writes in "action": {"name": ...}; arguments names the extra string
 * fields the model may fill, each with a short description for the prompt. A name core already uses (travel, stay,
 * find, sell, ...) or another plugin offered first is dropped and logged. When the model chooses the action, only
 * this plugin hears bgl.action.chosen. The filter runs inside a Background Life run, so it must be quick and must
 * not call a model.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api\Payload;

use InvalidArgumentException;

final class BglActionsPayload
{
    public const MAX_OFFERS = 3;
    public const MAX_DESCRIPTION = 600;
    public const MAX_ARGUMENTS = 4;
    public const MAX_ARGUMENT_DESCRIPTION = 200;

    /**
     * @param list<array{name: string, description: string, arguments: array<string, string>}> $offers
     */
    public function __construct(
        public readonly BglActionContext $context,
        public readonly array $offers = [],
    ) {
    }

    /**
     * Returns a copy that also offers this action. At most MAX_OFFERS per plugin; more are ignored.
     *
     * @param string $name Lowercase snake_case, 2 to 40 characters, such as "make_love".
     * @param string $description When and why to choose it, for the prompt (at most MAX_DESCRIPTION characters).
     * @param array<string, string> $arguments Optional string fields the model may fill, name => description.
     * @throws InvalidArgumentException When the name, description or arguments are malformed.
     */
    public function offer(string $name, string $description, array $arguments = []): self
    {
        if (preg_match('/\A[a-z][a-z0-9_]{1,39}\z/', $name) !== 1) {
            throw new InvalidArgumentException('A Background Life action name is lowercase snake_case of 2 to 40 characters, such as "make_love".');
        }
        $description = trim($description);
        if ($description === '' || mb_strlen($description) > self::MAX_DESCRIPTION) {
            throw new InvalidArgumentException('A Background Life action needs a description of at most ' . self::MAX_DESCRIPTION . ' characters.');
        }
        if (count($arguments) > self::MAX_ARGUMENTS) {
            throw new InvalidArgumentException('A Background Life action has at most ' . self::MAX_ARGUMENTS . ' arguments.');
        }
        $checked = [];
        foreach ($arguments as $argument => $text) {
            if (!is_string($argument) || preg_match('/\A[a-z][a-z0-9_]{0,39}\z/', $argument) !== 1 || $argument === 'name'
                || !is_string($text) || trim($text) === '' || mb_strlen($text) > self::MAX_ARGUMENT_DESCRIPTION) {
                throw new InvalidArgumentException('Each argument is a lowercase snake_case name other than "name" with a description of at most '
                    . self::MAX_ARGUMENT_DESCRIPTION . ' characters.');
            }
            $checked[$argument] = trim($text);
        }
        if (count($this->offers) >= self::MAX_OFFERS) {
            return $this;
        }

        return new self($this->context, [...$this->offers, ['name' => $name, 'description' => $description, 'arguments' => $checked]]);
    }
}

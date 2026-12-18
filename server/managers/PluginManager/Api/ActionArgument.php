<?php

/**
 * One named argument of a server action, bound to a dialogue field the reply or the second call already has.
 *
 * Both resolution modes bind target to action_target and item to action_item.
 * Any other name or type is kept so the declaration can say it is not offered.
 *
 * @api
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager\Api;

final class ActionArgument
{
    /** The longest value the server will pass to a handler, in bytes. */
    public const MAX_BYTES = 200;

    /** The longest instruction shown to the model, in bytes. */
    public const MAX_INSTRUCTION_BYTES = 300;

    /** Names the dialogue route can actually carry. */
    public const BINDABLE_NAMES = ['target', 'item'];

    /** @var list<string> */
    private array $options;

    /**
     * @param list<string> $options Closed values when $type is enum. Ignored for a plain string.
     */
    public function __construct(
        public readonly string $name,
        public readonly string $type,
        public readonly bool $required,
        public readonly string $instruction,
        array $options = [],
    ) {
        $this->options = array_values($options);
    }

    /**
     * Returns a required or optional string argument.
     */
    public static function string(string $name, bool $required, string $instruction): self
    {
        return new self($name, 'string', $required, $instruction);
    }

    /**
     * Returns a string argument whose value must be one of $options.
     *
     * @param list<string> $options
     */
    public static function enum(string $name, bool $required, string $instruction, array $options): self
    {
        return new self($name, 'enum', $required, $instruction, $options);
    }

    /**
     * Returns the enum options, copied so a caller cannot change the declaration.
     *
     * @return list<string>
     */
    public function options(): array
    {
        return $this->options;
    }

    /**
     * Returns why this argument cannot be checked, or null when the server can bind it.
     */
    public function rejection(): ?string
    {
        // A bad name and a bad type are both reported. Either one keeps the argument out of the prompt.
        $notes = [];
        if (!in_array($this->name, self::BINDABLE_NAMES, true)) {
            $notes[] = "Argument '{$this->name}' is not offered. The server can bind target to action_target and item to action_item.";
        }
        if ($this->type !== 'string' && $this->type !== 'enum') {
            $notes[] = "Argument '{$this->name}' has type '{$this->type}', which is not a dialogue field this server checks.";
        }
        if ($notes !== []) {
            return implode(' ', $notes);
        }
        $instruction = trim($this->instruction);
        if ($instruction === '' || strlen($instruction) > self::MAX_INSTRUCTION_BYTES) {
            return "Argument '{$this->name}' needs an instruction of at most " . self::MAX_INSTRUCTION_BYTES . ' bytes.';
        }
        if ($this->type !== 'enum') {
            return null;
        }
        if ($this->options === [] || count($this->options) > 16) {
            return "Argument '{$this->name}' needs between 1 and 16 enum options.";
        }
        foreach ($this->options as $option) {
            if (trim($option) === '' || strlen($option) > self::MAX_BYTES) {
                return "Argument '{$this->name}' has an enum option that is not a short string.";
            }
        }

        return null;
    }

    /**
     * Returns the instruction the second call shows beside this argument's name.
     */
    public function resolverText(): string
    {
        $text = trim($this->instruction);
        if ($this->type !== 'enum') {
            return $text;
        }

        return $text . ' One of: ' . implode(', ', $this->options) . '.';
    }
}

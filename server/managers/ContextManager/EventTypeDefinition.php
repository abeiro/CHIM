<?php

/**
 * Describes one event type: what it means, what its payload holds, who records it and who may see it.
 *
 * EventTypeRegistry builds the core types from the enum, the normalizers and
 * ContextManager's visibility lists. A plugin type comes from the
 * plugin's manifest, and its payload is checked against the declared
 * fields here, because the game or another program sends it.
 */
declare(strict_types=1);

namespace Chevo\Managers\ContextManager;

use Chevo\Managers\ContextManager\Normalizer\TimeSkipEventNormalizer;
use InvalidArgumentException;

final class EventTypeDefinition
{
    // Who has an event of the type in its history.
    public const VISIBLE_PRESENT = 'present';
    public const VISIBLE_PRESENT_OR_PARTY = 'present_or_party';
    public const VISIBLE_EVERYONE = 'everyone';
    public const VISIBLE_OWN_NPC = 'own_npc';
    public const VISIBLE_NEVER = 'never';

    public const RECORDED_BY_GAME = 'game';
    public const RECORDED_BY_SERVER = 'server';

    // The types a payload field can be declared with; "list" only describes core fields, plugins cannot declare it.
    public const FIELD_TYPES = ['string', 'integer', 'number', 'boolean', 'enum'];
    // Longest narrative text, and longest text field, of a plugin event, in characters.
    public const MAX_TEXT_LENGTH = 2000;
    // Longest lifetime of an event, in game hours: the month that is also the longest time skip.
    public const MAX_LIFETIME_HOURS = TimeSkipEventNormalizer::MAX_HOURS;
    // The field every plugin event carries: the line the prompt shows.
    public const TEXT_FIELD = 'text';

    /**
     * Keeps an already checked description; EventTypeRegistry and fromPlugin() create them.
     *
     * @param list<array{name: string, type: string, required: bool, description: string, options?: list<string>}> $fields
     * @param list<string> $roles Roles some character of the event must have.
     * @param string|null $includeSwitch The setting that takes the type out of prompts: a ConfigManager key, or a setting of the plugin.
     * @param float|null $lifetimeHours Game hours after which an event of the type is no longer offered to prompts.
     * @param string|null $pluginId The plugin that declared the type; null for a core type.
     * @param bool $included For a plugin type, whether its switch is on; a core switch is resolved per NPC by ConfigManager.
     */
    public function __construct(
        public readonly string $name,
        public readonly string $description,
        public readonly string $recordedBy,
        public readonly array $fields,
        public readonly array $roles,
        public readonly string $visibleTo,
        public readonly ?string $includeSwitch,
        public readonly ?float $lifetimeHours = null,
        public readonly ?string $pluginId = null,
        public readonly bool $included = true,
    ) {
    }

    /**
     * Builds the definition of a type an enabled plugin declared in its manifest.
     *
     * The declaration was checked by ManifestReader when the plugin was
     * enabled, so it is only read here. Every plugin event carries the
     * narrative text, which is added as the first field.
     *
     * @param array<string, mixed> $declaration One entry of the manifest's "event_types".
     */
    public static function fromPlugin(string $pluginId, string $name, array $declaration, bool $included): self
    {
        $fields = [[
            'name' => self::TEXT_FIELD,
            'type' => 'string',
            'required' => true,
            'description' => 'The line the prompt shows for the event.',
        ]];
        foreach ($declaration['fields'] ?? [] as $fieldName => $field) {
            $entry = [
                'name' => (string) $fieldName,
                'type' => (string) $field['type'],
                'required' => ($field['required'] ?? false) === true,
                'description' => (string) ($field['description'] ?? ''),
            ];
            if ($entry['type'] === 'enum') {
                $entry['options'] = array_values($field['options']);
            }
            $fields[] = $entry;
        }
        $lifetime = $declaration['lifetime_hours'] ?? null;

        return new self(
            self::pluginTypeName($pluginId, $name),
            (string) ($declaration['description'] ?? ''),
            self::RECORDED_BY_GAME,
            $fields,
            array_values($declaration['roles'] ?? []),
            ($declaration['visible_to_npcs'] ?? true) === true ? self::VISIBLE_PRESENT_OR_PARTY : self::VISIBLE_NEVER,
            self::includeSettingName($name),
            $lifetime === null ? null : (float) $lifetime,
            $pluginId,
            $included
        );
    }

    /**
     * Returns the wire name of a plugin's type: "plugin.", the plugin id, a dot and the type's own name.
     */
    public static function pluginTypeName(string $pluginId, string $name): string
    {
        return "plugin.{$pluginId}.{$name}";
    }

    /**
     * Returns the name of the boolean plugin setting that switches a type in or out of prompts.
     */
    public static function includeSettingName(string $name): string
    {
        return 'include_' . $name;
    }

    /**
     * Tells whether prompts are offered events of the type now: some NPC may see it and its plugin switch is on.
     */
    public function isOffered(): bool
    {
        return $this->visibleTo !== self::VISIBLE_NEVER && $this->included;
    }

    /**
     * Checks the payload of a plugin event against the declared fields.
     *
     * The text and every required field must be there, each field must have
     * its declared type, and a field nobody declared is refused, so nothing
     * unchecked is stored or shown to a model.
     *
     * @param array<string, mixed> $payload
     * @throws InvalidArgumentException When the payload does not fit the declaration.
     */
    public function checkPayload(array $payload): void
    {
        $declared = array_column($this->fields, null, 'name');
        foreach (array_keys($payload) as $key) {
            if (!isset($declared[$key])) {
                throw new InvalidArgumentException("A {$this->name} event has no payload field \"{$key}\".");
            }
        }
        foreach ($this->fields as $field) {
            $name = $field['name'];
            if (!array_key_exists($name, $payload)) {
                if ($field['required']) {
                    throw new InvalidArgumentException("A {$this->name} event needs payload.{$name}.");
                }
                continue;
            }
            $problem = self::fieldProblem($payload[$name], $field);
            if ($problem !== null) {
                throw new InvalidArgumentException("payload.{$name} of a {$this->name} event must be {$problem}.");
            }
        }
    }

    /**
     * Describes the type for the reference: every key is always present, so the output is the same shape for every type.
     *
     * @return array<string, mixed>
     */
    public function toArray(): array
    {
        return [
            'name' => $this->name,
            'description' => $this->description,
            'source' => $this->pluginId === null ? 'core' : 'plugin',
            'plugin_id' => $this->pluginId,
            'recorded_by' => $this->recordedBy,
            'stored' => true,
            'fields' => $this->fields,
            'roles' => $this->roles,
            'visible_to' => $this->visibleTo,
            'include_switch' => $this->includeSwitch,
            'included' => $this->pluginId === null ? null : $this->included,
            'lifetime_hours' => $this->lifetimeHours,
        ];
    }

    /**
     * Returns what a field value should have been, or null when it fits its declaration.
     *
     * @param array{name: string, type: string, required: bool, description: string, options?: list<string>} $field
     */
    private static function fieldProblem(mixed $value, array $field): ?string
    {
        switch ($field['type']) {
            case 'string':
                $fits = is_string($value) && mb_strlen($value) <= self::MAX_TEXT_LENGTH && (!$field['required'] || trim($value) !== '');

                return $fits ? null : 'text of at most ' . self::MAX_TEXT_LENGTH . ' characters' . ($field['required'] ? ', not empty' : '');
            case 'integer':
                return is_int($value) ? null : 'a whole number';
            case 'number':
                return (is_int($value) || is_float($value)) && is_finite((float) $value) ? null : 'a number';
            case 'boolean':
                return is_bool($value) ? null : 'true or false';
            case 'enum':
                return in_array($value, $field['options'] ?? [], true) ? null : 'one of: ' . implode(', ', $field['options'] ?? []);
            default:
                return 'left out: its type is not supported';
        }
    }
}

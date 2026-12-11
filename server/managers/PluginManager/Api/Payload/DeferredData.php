<?php

/**
 * Reads typed fields from the stored array of a deferred payload; used by the fromArray() methods.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager\Api\Payload;

use InvalidArgumentException;

final class DeferredData
{
    /**
     * Returns a text field.
     *
     * @param array<string, mixed> $data
     * @throws InvalidArgumentException When the field is not a text.
     */
    public static function string(array $data, string $field): string
    {
        return is_string($data[$field] ?? null) ? $data[$field] : throw self::invalid($field, 'a text');
    }

    /**
     * Returns a text field that may be null.
     *
     * @param array<string, mixed> $data
     * @throws InvalidArgumentException When the field is neither a text nor null.
     */
    public static function nullableString(array $data, string $field): ?string
    {
        return ($data[$field] ?? null) === null ? null : self::string($data, $field);
    }

    /**
     * Returns a whole number field.
     *
     * @param array<string, mixed> $data
     * @throws InvalidArgumentException When the field is not a whole number.
     */
    public static function int(array $data, string $field): int
    {
        return is_int($data[$field] ?? null) ? $data[$field] : throw self::invalid($field, 'a whole number');
    }

    /**
     * Returns a whole number field that may be null.
     *
     * @param array<string, mixed> $data
     * @throws InvalidArgumentException When the field is neither a whole number nor null.
     */
    public static function nullableInt(array $data, string $field): ?int
    {
        return ($data[$field] ?? null) === null ? null : self::int($data, $field);
    }

    /**
     * Returns a true/false field.
     *
     * @param array<string, mixed> $data
     * @throws InvalidArgumentException When the field is not a boolean.
     */
    public static function bool(array $data, string $field): bool
    {
        return is_bool($data[$field] ?? null) ? $data[$field] : throw self::invalid($field, 'true or false');
    }

    /**
     * Returns a list or object field.
     *
     * @param array<string, mixed> $data
     * @return array<mixed>
     * @throws InvalidArgumentException When the field is not an array.
     */
    public static function array(array $data, string $field): array
    {
        return is_array($data[$field] ?? null) ? $data[$field] : throw self::invalid($field, 'a list or an object');
    }

    /**
     * Builds the error for a field of the wrong type.
     */
    private static function invalid(string $field, string $expected): InvalidArgumentException
    {
        return new InvalidArgumentException("The stored event field \"{$field}\" must be {$expected}.");
    }
}

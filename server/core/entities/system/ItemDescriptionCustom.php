<?php

/**
 * Provides application-facing operations for authored item descriptions: writing one and removing one.
 *
 * An authored row uses the same exact key as the supplied description it
 * replaces, checked by ItemDescription::canonicalKey(). Its text is stored as
 * written. While its description has text it is what prompts show; a blank or
 * missing description, or removing the row, shows the supplied one again.
 * ItemDescriptionAdmin adds reviewed administration around these writes.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\ItemDescriptionCustomDAO;
use Chevo\Core\Entities\Base\AbstractItemDescriptionCustom;
use DateTimeImmutable;
use InvalidArgumentException;

class ItemDescriptionCustom extends AbstractItemDescriptionCustom
{
    // The longest authored name and description, in characters.
    private const MAX_NAME_LENGTH = 255;
    private const MAX_DESCRIPTION_LENGTH = 4000;

    /**
     * Creates or replaces the authored description of one key.
     *
     * @throws InvalidArgumentException When the key is not valid, or a text is too long or not valid UTF-8.
     */
    public static function put(mixed $plugin, mixed $baseid, ?string $name, ?string $description, DateTimeImmutable $now, string $origin = 'manual'): void
    {
        $key = ItemDescription::canonicalKey($plugin, $baseid);
        self::checkText($name, 'name', self::MAX_NAME_LENGTH);
        self::checkText($description, 'description', self::MAX_DESCRIPTION_LENGTH);
        ItemDescriptionCustomDAO::save($key['plugin'], $key['baseid'], $name, $description, $now, $origin);
    }

    /**
     * Removes the authored description of one key, so the supplied one shows again; tells whether there was one.
     *
     * @throws InvalidArgumentException When the key is not valid.
     */
    public static function remove(mixed $plugin, mixed $baseid): bool
    {
        $key = ItemDescription::canonicalKey($plugin, $baseid);

        return ItemDescriptionCustomDAO::delete($key['plugin'], $key['baseid']);
    }

    /**
     * Refuses a text that is not valid UTF-8 or longer than its limit; null is allowed.
     */
    private static function checkText(?string $text, string $field, int $maximum): void
    {
        if ($text !== null && (!mb_check_encoding($text, 'UTF-8') || mb_strlen($text) > $maximum)) {
            throw new InvalidArgumentException("The authored {$field} must be valid UTF-8 of at most {$maximum} characters.");
        }
    }
}

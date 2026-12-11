<?php

/**
 * Represents an STT connector used by application code.
 */
declare(strict_types=1);

namespace Chevo\Core\Entities\System;

use Chevo\Core\DbManager\Dao\SttConnectorDAO;
use Chevo\Core\Entities\Base\AbstractSttConnector;

class SttConnector extends AbstractSttConnector
{
    use CopiesMappedEntity;

    /**
     * Returns the STT connector with the given identifier, or null when it does not exist.
     */
    public static function findById(int $id): ?self
    {
        $connector = SttConnectorDAO::find($id);

        return $connector === null ? null : self::copyOf($connector);
    }
}

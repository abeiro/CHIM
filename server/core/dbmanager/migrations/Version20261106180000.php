<?php

/**
 * Adds the item description tables: supplied descriptions from the pinned catalog package and authored overrides.
 *
 * core_item_description holds the package rows and is only written by the
 * explicit catalog import. core_item_description_custom holds authored text
 * under the same exact key, with no foreign key to the supplied rows, so an
 * import never deletes or changes it. Both tables are keyed by the plugin's
 * canonical name (trimmed, lowercased, as core_plugins stores it) and the
 * FormID local to that plugin (eight uppercase hexadecimal digits with the
 * load-order byte zero); a .esl plugin is always light, so its local FormID
 * fits in three digits. The checks keep any other key out of both tables.
 *
 * Nothing here refers to an NPC, a playthrough or a save: a description
 * belongs to a base object of a plugin and is the same in every game.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261106180000 extends AbstractMigration
{
    // The key rules both tables share, as column checks.
    private const KEY_CHECKS = "CHECK (plugin <> '' AND plugin = lower(btrim(plugin))), "
        . "CHECK (baseid ~ '^00[0-9A-F]{6}$'), "
        . "CHECK (plugin NOT LIKE '%.esl' OR baseid ~ '^00000[0-9A-F]{3}$'), ";

    /**
     * Creates the supplied and authored description tables.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_item_description ('
            . 'plugin VARCHAR(255) NOT NULL, baseid VARCHAR(8) NOT NULL, reported_plugin TEXT NOT NULL, '
            . 'name TEXT NOT NULL, description TEXT NOT NULL, '
            . 'catalog_version TEXT NOT NULL, row_sha256 VARCHAR(64) NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . self::KEY_CHECKS
            . 'PRIMARY KEY (plugin, baseid)'
            . ')'
        );

        $this->addSql(
            'CREATE TABLE public.core_item_description_custom ('
            . 'plugin VARCHAR(255) NOT NULL, baseid VARCHAR(8) NOT NULL, '
            . 'name TEXT DEFAULT NULL, description TEXT DEFAULT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'updated_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . self::KEY_CHECKS
            . 'PRIMARY KEY (plugin, baseid)'
            . ')'
        );
    }

    /**
     * Drops both tables, authored descriptions included.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_item_description_custom');
        $this->addSql('DROP TABLE public.core_item_description');
    }
}

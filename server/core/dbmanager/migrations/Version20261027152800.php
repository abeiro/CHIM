<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Seeds the built-in Skyrim plugins required by the application.
 */
final class Version20261027152800 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(
            "INSERT INTO public.core_plugins "
            . "(reported_name, is_light, compile_index, small_file_compile_index, "
            . "partial_index, formid_prefix, updated_at, canonical_name) VALUES "
            . "('Skyrim.esm', FALSE, 0, 0, 0, '00', '2026-10-18 14:54:24.756249', 'skyrim.esm'), "
            . "('Update.esm', FALSE, 1, 0, 1, '01', '2026-10-18 14:54:24.756883', 'update.esm'), "
            . "('Dawnguard.esm', FALSE, 2, 0, 2, '02', '2026-10-18 14:54:24.757463', 'dawnguard.esm'), "
            . "('HearthFires.esm', FALSE, 3, 0, 3, '03', '2026-10-18 14:54:24.758031', 'hearthfires.esm'), "
            . "('Dragonborn.esm', FALSE, 4, 0, 4, '04', '2026-10-18 14:54:24.758595', 'dragonborn.esm') "
            . "ON CONFLICT (canonical_name) DO UPDATE SET "
            . "reported_name = EXCLUDED.reported_name, "
            . "is_light = EXCLUDED.is_light, "
            . "compile_index = EXCLUDED.compile_index, "
            . "small_file_compile_index = EXCLUDED.small_file_compile_index, "
            . "partial_index = EXCLUDED.partial_index, "
            . "formid_prefix = EXCLUDED.formid_prefix, "
            . "updated_at = EXCLUDED.updated_at"
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql(
            "DELETE FROM public.core_plugins "
            . "WHERE canonical_name IN "
            . "('skyrim.esm', 'update.esm', 'dawnguard.esm', "
            . "'hearthfires.esm', 'dragonborn.esm')"
        );
    }
}

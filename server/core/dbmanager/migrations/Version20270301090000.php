<?php

/**
 * Lets an offline narrator's settings hold narrator_actions_enabled, the Narrators page's per-narrator switch.
 *
 * The settings check of core_narrator_authored refuses any key it does not know, so it is widened by this one
 * boolean, with the same rule as the other switches. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

require_once __DIR__ . '/Version20261202130100.php';

final class Version20270301090000 extends AbstractMigration
{
    private const FLAG = 'narrator_actions_enabled';

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Let a narrator turn narrator actions off for itself';
    }

    /**
     * Replaces the settings check with one that also accepts the switch.
     */
    public function up(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_narrator_authored DROP CONSTRAINT IF EXISTS core_narrator_authored_settings_shape');
        $this->addSql(
            'ALTER TABLE core_narrator_authored ADD CONSTRAINT core_narrator_authored_settings_shape CHECK ('
            . Version20261202130100::settingsCheck([self::FLAG]) . ')'
        );
    }

    /**
     * Removes the switch from every row and restores the previous check.
     */
    public function down(Schema $schema): void
    {
        $this->addSql('ALTER TABLE core_narrator_authored DROP CONSTRAINT IF EXISTS core_narrator_authored_settings_shape');
        $this->addSql("UPDATE core_narrator_authored SET settings = settings - '" . self::FLAG . "' WHERE jsonb_exists(settings, '" . self::FLAG . "')");
        $this->addSql(
            'ALTER TABLE core_narrator_authored ADD CONSTRAINT core_narrator_authored_settings_shape CHECK ('
            . Version20261202130100::settingsCheck() . ')'
        );
    }
}

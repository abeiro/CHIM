<?php

/**
 * Seeds one music connector preset per music service (ElevenLabs Music, Suno, MiniMax Music and ACE-Step), like the
 * STT page's one preset per service. A service that already has a saved connector keeps it and gets no second row,
 * so a fresh install and an upgrade end the same and running it again changes nothing. The music selection
 * (music.connector_id) is not set: music stays off until a preset is chosen in Global Settings.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270116090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Seed one music connector preset per music service';
    }

    /**
     * Inserts the default preset of each service that has no saved connector.
     */
    public function up(Schema $schema): void
    {
        $style = 'Solo medieval tavern bard singing clearly, acoustic lute, gentle hand drum, folk ballad, no modern instruments';
        $presets = [
            ['ElevenLabs Music', 'eleven', 'music_v2_5', null, 30],
            ['Suno', 'suno', 'V6', null, 30],
            ['MiniMax Music', 'minimax', 'v2.6', null, null],
            ['ACE-Step', 'ace', 'server-default', 'http://127.0.0.1:8001', 30],
        ];
        foreach ($presets as [$label, $driver, $model, $url, $duration]) {
            $this->addSql(
                'INSERT INTO public.core_music_connector (label, driver, model, url, duration, style, conversion) '
                . "SELECT ?, ?, ?, ?, ?, ?, 'off' "
                . 'WHERE NOT EXISTS (SELECT 1 FROM public.core_music_connector WHERE driver = ?)',
                [$label, $driver, $model, $url, $duration, $style, $driver]
            );
        }
    }

    /**
     * Leaves the presets in place: they may hold the user's saved music settings.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException('Removing the music presets would discard saved music settings.');
    }
}

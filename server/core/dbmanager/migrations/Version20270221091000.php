<?php

/**
 * Keeps a saved Player Auto Chat text active after the shipped text grew.
 *
 * The rules about the line's content and language moved from the code into the shipped player_auto_chat text. A saved
 * replacement is used only while its shipped_digest matches the shipped text, so without this every saved one would be
 * ignored. Only a replacement saved against the previous text is moved to the new one; its wording is not changed, and
 * it now decides those rules alone. Running it again changes nothing.
 *
 * First published in the abeiro fork as Version20270221090000, a number RANGROO gave to the hidden Global profile
 * migration. Databases that ran it under that number get the other one from Version20270221092000.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270221091000 extends AbstractMigration
{
    private const BEFORE = '1c47f08ed2efccc9f9771de913a6e9e42ea836e8ba41de77a0b7b165988095e7';
    private const AFTER = 'd173ff216dc6db5cfa0188ab0e3dc42be13ab7dec3c566b592c164329b1c218d';

    /** Describes the migration in the status list. */
    public function getDescription(): string
    {
        return 'Keep saved Player Auto Chat texts active after the shipped text changed';
    }

    /** Points saved replacements at the new shipped text. */
    public function up(Schema $schema): void
    {
        $this->move(self::BEFORE, self::AFTER);
    }

    /** Points them back at the previous shipped text. */
    public function down(Schema $schema): void
    {
        $this->move(self::AFTER, self::BEFORE);
    }

    private function move(string $from, string $to): void
    {
        $this->addSql(
            "UPDATE core_prompt_template_override SET shipped_digest = ? WHERE template_id = 'player_auto_chat' AND shipped_digest = ?",
            [$to, $from]
        );
    }
}

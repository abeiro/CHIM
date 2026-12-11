<?php

/**
 * Tests the checks on Cheat Mode's console command: which lines may carry it and which commands may be run.
 */
declare(strict_types=1);

namespace Chevo\Tests\ActionsManager;

use Chevo\Managers\ActionsManager\CheatConsoleAction;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

final class CheatConsoleActionTest extends TestCase
{
    public function testAcceptsOrdinaryCommandsTrimmed(): void
    {
        $this->assertSame('player.additem f 1000', CheatConsoleAction::acceptCommand('  player.additem f 1000 '));
        $this->assertSame('set gamehour to 22', CheatConsoleAction::acceptCommand('set gamehour to 22'));
        $this->assertSame('tgm', CheatConsoleAction::acceptCommand('tgm'));
        $this->assertSame(['console_command' => 'tgm'], CheatConsoleAction::result('tgm'));
    }

    /**
     * @return array<string, array{mixed}>
     */
    public static function refusedCommands(): array
    {
        return [
            'quit' => ['qqq'],
            'quit long' => ['QuitGame'],
            'batch file' => ['bat cheats'],
            'save' => ['save mysave'],
            'load' => ['load mysave'],
            'menus' => ['tm'],
            'collision with reference' => ['player.tcl'],
            'empty' => ['   '],
            'two lines' => ["player.additem f 1\nqqq"],
            'too long' => [str_repeat('a', CheatConsoleAction::MAX_LENGTH + 1)],
            'not a string' => [5],
            'null' => [null],
        ];
    }

    #[DataProvider('refusedCommands')]
    public function testRefusesBlockedOrMalformedCommands(mixed $command): void
    {
        $this->assertNull(CheatConsoleAction::acceptCommand($command));
    }

    public function testOnlyACheatModeDirectLineQualifies(): void
    {
        $line = ['type' => 'dialogue.request', 'dialogue' => ['text' => 'Gold!', 'input_mode' => 'standard', 'compliance' => 'obey']];
        $this->assertTrue(CheatConsoleAction::cheatLine($line));
        $this->assertTrue(CheatConsoleAction::cheatLine(array_replace_recursive($line, ['dialogue' => ['input_mode' => 'voice']])));
        $this->assertFalse(CheatConsoleAction::cheatLine(array_replace_recursive($line, ['dialogue' => ['input_mode' => 'director']])));
        $this->assertFalse(CheatConsoleAction::cheatLine(array_replace_recursive($line, ['type' => 'dialogue.rechat'])));
        unset($line['dialogue']['compliance']);
        $this->assertFalse(CheatConsoleAction::cheatLine($line));
    }
}

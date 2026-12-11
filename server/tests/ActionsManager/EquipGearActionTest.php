<?php

/** Covers the original inventory boundary for Equip Gear. */
declare(strict_types=1);

namespace Chevo\Tests\ActionsManager;

use Chevo\Managers\ActionsManager\EquipGearAction;
use Chevo\Managers\CharacterManager\InventoryObservation;
use PHPUnit\Framework\TestCase;

final class EquipGearActionTest extends TestCase
{
    public function testAnPluginCannotMakeAnOriginallyAmbiguousFormEligible(): void
    {
        $owner = '0001A694';
        $item = ['name' => 'Iron Sword', 'count' => 1, 'equipped' => false,
            'base_rid' => '00012EB6', 'base_plugin' => 'skyrim.esm'];
        $original = InventoryObservation::canonical([
            'owner_rid' => $owner,
            'items' => [$item, $item],
            'gold' => 0,
            'truncated' => false,
        ], 'listener_inventory');
        $changed = $original;
        array_pop($changed['items']);

        $fenced = InventoryObservation::afterPlugins(EquipGearAction::freezeInventory($original), $owner, $changed, $owner);
        $this->assertSame([], EquipGearAction::offeredForms($fenced));
        $this->assertSame([['base_rid' => '00012EB6', 'base_plugin' => 'skyrim.esm']], EquipGearAction::offeredForms($changed));
    }

    public function testAStackOfIdenticalGearIsOfferedAndFoodIsNot(): void
    {
        $inventory = InventoryObservation::canonical([
            'owner_rid' => '0001A694',
            'items' => [
                ['name' => 'Hunting Bow', 'count' => 5, 'equipped' => false, 'base_rid' => '00013985', 'base_plugin' => 'skyrim.esm'],
                ['name' => 'Long Bow', 'count' => 1, 'equipped' => false, 'base_rid' => '0003B562', 'base_plugin' => 'skyrim.esm'],
                ['name' => 'Dwarven Dagger', 'count' => 1, 'equipped' => true, 'base_rid' => '000139B4', 'base_plugin' => 'skyrim.esm'],
            ],
            'gold' => 0,
            'truncated' => false,
        ], 'listener_inventory');
        $inventory['items'][] = ['name' => 'Alto Wine', 'count' => 1, 'equipped' => false,
            'base_rid' => '0003133B', 'base_plugin' => 'skyrim.esm', 'consume_kind' => 'food'];

        $this->assertSame([
            ['base_rid' => '00013985', 'base_plugin' => 'skyrim.esm'],
            ['base_rid' => '0003B562', 'base_plugin' => 'skyrim.esm'],
        ], EquipGearAction::offeredForms($inventory));
    }

    public function testTheChatRowListsTheAcceptedFormsOnce(): void
    {
        $inventory = ['items' => [['name' => 'Hunting Bow', 'count' => 5, 'equipped' => false,
            'base_rid' => '00013985', 'base_plugin' => 'skyrim.esm']]];
        $rows = EquipGearAction::withOfferedForms(['equip_gear' => EquipGearAction::actions()[0]],
            EquipGearAction::offeredForms($inventory), $inventory);
        $text = json_encode($rows['equip_gear'], JSON_UNESCAPED_SLASHES);

        $this->assertSame(1, substr_count($text, '0x00013985'));
        $this->assertStringContainsString('Hunting Bow', $rows['equip_gear']['arguments']['item']);
    }
}

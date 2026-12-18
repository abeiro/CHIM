<?php

/**
 * Tests action metadata declarations, sparse overrides and the edit route's checks before any database work.
 */
declare(strict_types=1);

namespace Chim\Tests\ActionsManager;

use Chim\Managers\ActionsManager\ActionMetadata;
use Chim\Managers\ActionsManager\CastKnownSpellAction;
use Chim\Managers\ActionsManager\ActionMetadataEditor;
use Chim\Managers\ActionsManager\CompanionOrders;
use Chim\Managers\ActionsManager\ConfirmedTrading;
use Chim\Managers\ActionsManager\DialogueActions;
use Chim\Managers\ActionsManager\HireCarriageAction;
use Chim\Managers\ActionsManager\HireFerryAction;
use Chim\Managers\ActionsManager\NarratorActions;
use Chim\Managers\ActionsManager\RentRoomAction;
use Chim\Managers\ActionsManager\TakeGoldFromPlayerAction;
use Chim\Managers\ActionsManager\TurnActionSet;
use InvalidArgumentException;
use PHPUnit\Framework\TestCase;

final class ActionMetadataTest extends TestCase
{
    public function testCarriageRosterUsesTheSameValidationForEditingAndOffers(): void
    {
        $definition = ActionMetadata::definition(ActionMetadata::OWNER, HireCarriageAction::ACTION);
        $this->assertNotNull($definition);
        $roster = "Custom Driver\r\nBjorlam";
        ActionMetadata::checkEdit($definition, ['allowed_npc_names' => $roster], []);
        $policy = HireCarriageAction::policyFor(['allowed_npc_names' => $roster, 'cost_gold' => 25], true);
        $this->assertSame(['Custom Driver', 'Bjorlam'], $policy['allowed_npc_names']);
        $this->assertSame(25, $policy['cost_gold']);

        $duplicate = ['allowed_npc_names' => "Bjorlam\nbjorlam"];
        $this->assertTrue(ActionMetadata::project($definition, 1, $duplicate)['blocked_by_invalid_override']);
        $this->assertNull(HireCarriageAction::policyFor($duplicate, true));
        $this->expectException(InvalidArgumentException::class);
        ActionMetadata::checkEdit($definition, $duplicate, []);
    }

    /**
     * A ferry uses its own metadata defaults and accepts only its own destinations.
     */
    public function testFerryAndCarriageKeepIndependentMetadataAndRoutes(): void
    {
        $policy = HireFerryAction::policyFor([], false);
        $this->assertNotNull($policy);
        $this->assertSame(50, $policy['cost_gold']);
        $this->assertSame(['Gort', 'Harlaug', 'Jolf'], $policy['allowed_npc_names']);
        $this->assertSame("Giant's Tooth", HireFerryAction::destination("  GIANT'S TOOTH  "));
        $this->assertNull(HireCarriageAction::destination("Giant's Tooth"));
        $this->assertNull(HireFerryAction::destination('Whiterun'));
        $this->assertSame(['Dawnstar'], HireFerryAction::destinationsFromRequest(['Dawnstar', "Giant's Tooth"]));
        $this->assertSame([], HireFerryAction::destinationsFromRequest(["Giant's Tooth"]));
        $this->assertNull(HireFerryAction::policyFor(['cost_gold' => 0], true));
    }

    /** Built-ins ship in an explicit category, never Social by default, with the label their family declares. */
    public function testBuiltinsShipWithExplicitCategoriesAndDeclaredLabels(): void
    {
        $this->assertSame('magic', ActionMetadata::defaultCategory('cast_known_spell'));
        $this->assertSame('items', ActionMetadata::defaultCategory('open_inventory'));
        $this->assertSame('items', ActionMetadata::defaultCategory('accept_gift'));
        $this->assertSame('plans', ActionMetadata::defaultCategory('create_schedule'));
        $this->assertSame('social', ActionMetadata::defaultCategory('toast'));
        $this->assertSame('other', ActionMetadata::defaultCategory('inspect'));
        $this->assertSame('other', ActionMetadata::defaultCategory('a_later_action'));
        $this->assertContains('other', ActionMetadata::CATEGORIES);

        $this->assertSame('Return home', ActionMetadata::defaultLabel('return_back_home'));
        $this->assertSame('Cast spell', ActionMetadata::defaultLabel('cast_known_spell'));
        $this->assertSame('Grant item', ActionMetadata::defaultLabel(NarratorActions::SPAWN_ITEM));
        // A family label such as "Companion orders" names several actions, so each keeps its own reading.
        $this->assertSame('Follow player', ActionMetadata::defaultLabel('follow_player'));
        $this->assertSame('Offer sale', ActionMetadata::defaultLabel(ConfirmedTrading::ACTION));
        $this->assertSame('Return home', ActionMetadata::definition(ActionMetadata::OWNER, 'return_back_home')['fields']['label']['default']);
    }

    /** Keeps the sale defaults, bounds and immutable names separate. */
    public function testOfferSaleDeclaresTheEditableFields(): void
    {
        $definition = ActionMetadata::definition(ActionMetadata::OWNER, ConfirmedTrading::ACTION);
        $this->assertNotNull($definition);
        // Every built-in is editable; the self-managed ones come first, in their own order.
        $this->assertSame('ask', ActionMetadata::definition('core', 'sheathe_weapon')['fields']['confirmation']['options'][1] ?? null);
        // Follow has its own hold and still offers Ask; a cancelled question gives the hold back.
        $this->assertSame('ask', ActionMetadata::definition('core', 'follow_player')['fields']['confirmation']['options'][1] ?? null);
        $this->assertNotNull(ActionMetadata::definition('core', 'end_order'));
        $ids = array_column(ActionMetadata::definitions(), 'id');
        $this->assertSame([ConfirmedTrading::ACTION, CompanionOrders::ACTION, CompanionOrders::SLEEP_ACTION, TakeGoldFromPlayerAction::ACTION, RentRoomAction::ACTION, HireCarriageAction::ACTION, HireFerryAction::ACTION, CastKnownSpellAction::ACTION, 'attack', 'brawl', 'surrender', ...NarratorActions::ACTIONS], array_slice($ids, 0, count(ActionMetadata::SELF_MANAGED)));
        $this->assertNotContains('run_console_command', $ids);
        $this->assertContains('take_held_item', $ids);

        $action = ActionMetadata::project($definition, 0, []);
        $text = ConfirmedTrading::actions()[0];
        $this->assertSame(
            ['owner', 'id', 'protocol_name', 'revision', 'immutable', 'scopes', 'problems', 'has_overrides', 'sale_blocked_by_invalid_override', 'fields'],
            array_keys($action)
        );
        $this->assertSame(['npc'], $action['scopes']);
        $this->assertSame('core', $action['owner']);
        $this->assertSame('offer_sale', $action['id']);
        $this->assertSame('offer_sale', $action['protocol_name']);
        $this->assertSame(0, $action['revision']);
        $this->assertSame(['id', 'protocol_name'], $action['immutable']);
        $this->assertSame([], $action['problems']);
        $this->assertSame(['enabled', 'label', 'description', 'summary', 'max_price', 'return_message', 'category'], array_keys($action['fields']));
        $this->assertSame(
            ['type' => 'boolean', 'default' => true, 'supplied' => null, 'effective' => true],
            $action['fields']['enabled']
        );
        $this->assertSame('Offer sale', $action['fields']['label']['default']);
        $this->assertSame($text['description'], $action['fields']['description']['effective']);
        $this->assertSame($text['summary'], $action['fields']['summary']['effective']);
        $this->assertSame(ConfirmedTrading::MAX_PRICE, $action['fields']['max_price']['maximum']);
        $this->assertSame(0, $action['fields']['max_price']['minimum']);
        $this->assertNull($action['fields']['max_price']['supplied']);
    }

    /**
     * Explicit false and zero are stored; a value equal to the default is not, and reset removes a field.
     */
    public function testSparseOverridesKeepFalseAndZero(): void
    {
        $definition = $this->definition();
        $stored = ActionMetadata::nextOverrides($definition, [], ['enabled' => false, 'max_price' => 0, 'label' => 'Offer sale'], []);
        $this->assertSame(['enabled' => false, 'max_price' => 0], $stored);

        $projected = ActionMetadata::project($definition, 1, $stored);
        $this->assertFalse($projected['fields']['enabled']['supplied']);
        $this->assertFalse($projected['fields']['enabled']['effective']);
        $this->assertSame(0, $projected['fields']['max_price']['supplied']);
        $this->assertSame(0, $projected['fields']['max_price']['effective']);
        $this->assertNull($projected['fields']['label']['supplied']);
        $this->assertSame('Offer sale', $projected['fields']['label']['effective']);

        $cleared = ActionMetadata::nextOverrides($definition, $stored, ['enabled' => true], ['max_price']);
        $this->assertSame([], $cleared);
        $this->assertSame([], ActionMetadata::project($definition, 0, $cleared)['problems']);
    }

    /**
     * A stored value the declaration rejects is reported and does not become the effective value.
     */
    public function testIncompatibleStoredValuesStayOutOfTheEffectiveProjection(): void
    {
        $definition = $this->definition();
        $projected = ActionMetadata::project($definition, 4, ['enabled' => 'false', 'max_price' => -1, 'note' => 'kept']);
        $this->assertNull($projected['fields']['enabled']['supplied']);
        $this->assertTrue($projected['fields']['enabled']['effective']);
        $this->assertNull($projected['fields']['max_price']['supplied']);
        $this->assertSame(ConfirmedTrading::MAX_PRICE, $projected['fields']['max_price']['effective']);
        $this->assertSame(['enabled', 'max_price', 'note'], array_column($projected['problems'], 'field'));
        $this->assertSame('incompatible', $projected['problems'][0]['code']);
        $this->assertSame('incompatible', ActionMetadata::problems($definition, null)[0]['code']);

        $next = ActionMetadata::nextOverrides($definition, ['enabled' => false, 'max_price' => -1, 'note' => 'kept'], ['summary' => 'Sell one apple.'], []);
        $this->assertSame(['enabled' => false, 'max_price' => -1, 'note' => 'kept', 'summary' => 'Sell one apple.'], $next);
        $this->assertSame(
            ['missing_owner'],
            array_column(ActionMetadata::unowned('legacy', 'dance', 2)['problems'], 'code')
        );
    }

    /**
     * The stable ID, the protocol name and values outside the declaration are refused.
     */
    public function testOnlyDeclaredValuesAreAccepted(): void
    {
        $definition = $this->definition();
        $refusals = [
            [['protocol_name' => 'sale'], []],
            [['id' => 'offer_sale'], []],
            [['name' => 'offer_sale'], []],
            [['enabled' => 'false'], []],
            [['enabled' => 0], []],
            [['max_price' => '0'], []],
            [['max_price' => 0.0], []],
            [['max_price' => -1], []],
            [['max_price' => ConfirmedTrading::MAX_PRICE + 1], []],
            [['label' => '   '], []],
            [['summary' => "Sell\nnow"], []],
            [['enabled' => false], ['enabled']],
            [[], []],
        ];
        foreach ($refusals as [$set, $reset]) {
            try {
                ActionMetadata::checkEdit($definition, $set, $reset);
                $this->fail('Accepted ' . json_encode($set));
            } catch (InvalidArgumentException) {
                $this->addToAssertionCount(1);
            }
        }
        ActionMetadata::checkEdit($definition, ['max_price' => 0, 'enabled' => false], ['label']);
        $this->assertTrue(true);
    }

    /**
     * Reads are local only. A change must come from a page of this server with the action-metadata marker.
     */
    public function testWritesNeedALocalSameOriginPage(): void
    {
        $local = ['REMOTE_ADDR' => '127.0.0.1', 'HTTP_HOST' => 'localhost:8081'];
        $page = $local + [
            'HTTP_X_CHIM_REQUEST' => ActionMetadataEditor::MARKER,
            'CONTENT_TYPE' => 'application/json',
            'HTTP_ORIGIN' => 'http://localhost:8081',
            'HTTP_SEC_FETCH_SITE' => 'same-origin',
        ];

        $this->assertNull(ActionMetadataEditor::refusal($local, 'GET'));
        $this->assertNotSame('forbidden', ActionMetadataEditor::refusal(['REMOTE_ADDR' => '192.168.1.20', 'HTTP_HOST' => 'localhost'], 'GET'));
        $this->assertSame('invalid_origin', ActionMetadataEditor::refusal($local, 'PUT'));
        $this->assertNull(ActionMetadataEditor::refusal($page, 'POST'));
        $this->assertSame('invalid_origin', ActionMetadataEditor::refusal(['HTTP_X_CHIM_REQUEST' => 'npc-schedules'] + $page, 'PUT'));
    }

    /**
     * The path names the owner and the stable ID. Unknown actions are not routes.
     */
    public function testPathsNameTheOwningAction(): void
    {
        $this->assertSame(['kind' => 'list'], ActionMetadataEditor::readPath([]));
        $this->assertSame(['kind' => 'batch'], ActionMetadataEditor::readPath(['batch']));
        $action = ['kind' => 'action', 'owner' => 'core', 'id' => 'offer_sale'];
        $this->assertSame($action, ActionMetadataEditor::readPath(['core', 'offer_sale']));
        $this->assertSame(['kind' => 'reset', 'owner' => 'core', 'id' => 'offer_sale'], ActionMetadataEditor::readPath(['core', 'offer_sale', 'reset']));
        $this->assertSame(['kind' => 'action', 'owner' => 'core', 'id' => 'wait_here'], ActionMetadataEditor::readPath(['core', 'wait_here']));
        $this->assertSame(['kind' => 'action', 'owner' => 'core', 'id' => 'go_to_sleep'], ActionMetadataEditor::readPath(['core', 'go_to_sleep']));
        $this->assertSame(['kind' => 'action', 'owner' => 'core', 'id' => 'follow_player'], ActionMetadataEditor::readPath(['core', 'follow_player']));
        $this->assertNull(ActionMetadataEditor::readPath(['core', 'no_such_action']));
        $this->assertNull(ActionMetadataEditor::readPath(['Core', 'offer_sale']));
        $this->assertSame(['GET'], ActionMetadataEditor::methods(['kind' => 'list']));
        $this->assertSame(['GET', 'PUT'], ActionMetadataEditor::methods($action));
        $this->assertSame(['POST'], ActionMetadataEditor::methods(['kind' => 'reset']));
        $this->assertSame(['POST'], ActionMetadataEditor::methods(['kind' => 'batch']));
    }

    /**
     * A write body is the documented object, and false and zero stay JSON boolean and integer.
     */
    public function testWriteBodiesUseTheDocumentedSchema(): void
    {
        $edit = ActionMetadataEditor::readBody(
            '{"expected_revision":0,"set":{"enabled":false,"max_price":0},"reset":["summary"]}',
            ['kind' => 'action', 'owner' => 'core', 'id' => 'offer_sale']
        );
        $this->assertSame([
            'owner' => 'core',
            'id' => 'offer_sale',
            'expected_revision' => 0,
            'reset_action' => false,
            'set' => ['enabled' => false, 'max_price' => 0],
            'reset' => ['summary'],
        ], $edit[0]);
        $this->assertFalse($edit[0]['set']['enabled']);
        $this->assertSame(0, $edit[0]['set']['max_price']);

        $reset = ActionMetadataEditor::readBody('{"expected_revision":2}', ['kind' => 'reset', 'owner' => 'core', 'id' => 'offer_sale']);
        $this->assertTrue($reset[0]['reset_action']);
        $this->assertSame(2, $reset[0]['expected_revision']);

        $batch = ActionMetadataEditor::readBody(
            '{"changes":[{"owner":"core","id":"offer_sale","expected_revision":1,"reset_action":true}]}',
            ['kind' => 'batch']
        );
        $this->assertTrue($batch[0]['reset_action']);

        $bad = [
            ['{"expected_revision":"0","set":{},"reset":[]}', ['kind' => 'action', 'owner' => 'core', 'id' => 'offer_sale']],
            ['{"expected_revision":0,"set":{"protocol_name":"sale"},"reset":[]}', ['kind' => 'action', 'owner' => 'core', 'id' => 'offer_sale']],
            ['{"expected_revision":0,"set":{"max_price":100001},"reset":[]}', ['kind' => 'action', 'owner' => 'core', 'id' => 'offer_sale']],
            ['{"changes":[{"owner":"core","id":"offer_sale","expected_revision":0,"set":{"enabled":false},"reset":[]},{"owner":"core","id":"offer_sale","expected_revision":1,"reset_action":true}]}', ['kind' => 'batch']],
            ['{"changes":[{"owner":"plugin","id":"dance","expected_revision":0,"reset_action":true}]}', ['kind' => 'batch']],
        ];
        foreach ($bad as [$body, $path]) {
            try {
                ActionMetadataEditor::readBody($body, $path);
                $this->fail('Accepted ' . $body);
            } catch (InvalidArgumentException) {
                $this->addToAssertionCount(1);
            }
        }
        try {
            ActionMetadataEditor::readBody(
                '{"changes":[{"owner":"plugin","id":"dance","expected_revision":0,"reset_action":true}]}',
                ['kind' => 'batch']
            );
            $this->fail('Accepted an unknown action.');
        } catch (InvalidArgumentException $exception) {
            $this->assertSame('The action at changes[0] is not editable.', $exception->getMessage());
        }
    }

    /**
     * wait_here edits enablement, the catalog label and the two prompt texts. The wire name stays wait_here,
     * the game verb stays wait, and Follow, Release and Sit keep their gates.
     */
    public function testWaitHereUsesTheSaleShapeForTheTextsThePromptAlreadyShows(): void
    {
        $definition = ActionMetadata::definition(ActionMetadata::OWNER, CompanionOrders::ACTION);
        $this->assertNotNull($definition);
        $this->assertSame('wait_here', $definition['protocol_name']);
        $this->assertSame(['npc', 'director'], $definition['scopes']);
        $builtin = CompanionOrders::actions()[1];
        $action = ActionMetadata::project($definition, 0, []);
        $this->assertSame(
            ['owner', 'id', 'protocol_name', 'revision', 'immutable', 'scopes', 'problems', 'has_overrides', 'fields'],
            array_keys($action)
        );
        $this->assertArrayNotHasKey('sale_blocked_by_invalid_override', $action);
        $this->assertSame(['id', 'protocol_name'], $action['immutable']);
        $this->assertSame(['enabled', 'label', 'description', 'summary', 'return_message', 'category'], array_keys($action['fields']));
        $this->assertSame('Wait here', $action['fields']['label']['default']);
        $this->assertSame($builtin['description'], $action['fields']['description']['effective']);
        $this->assertSame($builtin['summary'], $action['fields']['summary']['effective']);
        $this->assertSame('wait', CompanionOrders::verbFor(CompanionOrders::ACTION));

        $empty = CompanionOrders::policyFor([], false);
        $this->assertNotNull($empty);
        $this->assertTrue($empty['enabled']);
        $orders = CompanionOrders::actions(true);
        $this->assertSame($orders, CompanionOrders::rowsForOffer($orders, $empty));
        $this->assertSame($builtin, CompanionOrders::withPolicy($builtin, $empty));

        $policy = CompanionOrders::policyFor([
            'enabled' => true,
            'label' => 'Hold',
            'summary' => 'Hold still.',
            'description' => 'Only when the player asks you to hold still.',
        ], true);
        $this->assertNotNull($policy);
        $row = CompanionOrders::withPolicy($builtin, $policy);
        $this->assertSame('wait_here', $row['name']);
        $this->assertSame('Hold still.', $row['summary']);
        $this->assertSame('Only when the player asks you to hold still.', $row['description']);
        $this->assertArrayNotHasKey('label', $row);
        $this->assertSame('Hold still.', DialogueActions::summarized([$row])[0]['description']);

        $disabled = CompanionOrders::policyFor(['enabled' => false, 'summary' => 'Hold still.'], true);
        $this->assertNotNull($disabled);
        $this->assertFalse($disabled['enabled']);
        $withoutWait = CompanionOrders::rowsForOffer(TurnActionSet::directorRows(true), $disabled);
        $this->assertSame(['follow_player', 'end_order', 'take_seat'], array_column($withoutWait, 'name'));
        $this->assertSame(
            ['follow_player', 'end_order'],
            array_column(CompanionOrders::rowsForOffer(TurnActionSet::directorRows(false), null), 'name')
        );
        $this->assertNull(CompanionOrders::policyFor(['enabled' => 'false'], true));
        $this->assertNull(CompanionOrders::policyFor(null, true));
        $this->assertSame(
            $builtin['description'],
            CompanionOrders::policyFor(['description' => "Stay\nhere"], true)['description']
        );

        try {
            ActionMetadata::checkEdit($definition, ['max_price' => 1], []);
            $this->fail('Accepted a price cap on wait_here.');
        } catch (InvalidArgumentException) {
            $this->addToAssertionCount(1);
        }
        $parsed = ActionMetadataEditor::readBody(
            '{"changes":[{"owner":"core","id":"wait_here","expected_revision":0,"set":{"enabled":false},"reset":[]},{"owner":"core","id":"offer_sale","expected_revision":1,"set":{"label":"Sale"},"reset":[]}]}',
            ['kind' => 'batch']
        );
        $this->assertSame(['wait_here', 'offer_sale'], array_column($parsed, 'id'));
        $this->assertFalse($parsed[0]['set']['enabled']);
    }

    /**
     * go_to_sleep edits the same four fields as Wait. The wire name stays go_to_sleep, scopes are npc
     * and director, and an empty store stays enabled. Unknown fields and a price cap are not editable.
     */
    public function testGoToSleepUsesTheWaitShapeForTheTextsThePromptAlreadyShows(): void
    {
        $definition = ActionMetadata::definition(ActionMetadata::OWNER, CompanionOrders::SLEEP_ACTION);
        $this->assertNotNull($definition);
        $this->assertSame('go_to_sleep', $definition['protocol_name']);
        $this->assertSame(['npc', 'director'], $definition['scopes']);
        $builtin = CompanionOrders::actions(false, true)[3];
        $this->assertSame('go_to_sleep', $builtin['name']);
        $action = ActionMetadata::project($definition, 0, []);
        $this->assertSame(
            ['owner', 'id', 'protocol_name', 'revision', 'immutable', 'scopes', 'problems', 'has_overrides', 'fields'],
            array_keys($action)
        );
        $this->assertArrayNotHasKey('sale_blocked_by_invalid_override', $action);
        $this->assertArrayNotHasKey('blocked_by_invalid_override', $action);
        $this->assertSame(['id', 'protocol_name'], $action['immutable']);
        $this->assertSame(['enabled', 'label', 'description', 'summary', 'return_message', 'category'], array_keys($action['fields']));
        $this->assertTrue($action['fields']['enabled']['default']);
        $this->assertSame('Go to sleep', $action['fields']['label']['default']);
        $this->assertSame($builtin['description'], $action['fields']['description']['effective']);
        $this->assertSame($builtin['summary'], $action['fields']['summary']['effective']);

        $empty = CompanionOrders::policyFor([], false, CompanionOrders::SLEEP_ACTION);
        $this->assertNotNull($empty);
        $this->assertTrue($empty['enabled']);
        $orders = CompanionOrders::actions(true, true);
        $this->assertSame($orders, CompanionOrders::sleepRowsForOffer($orders, $empty));
        $this->assertSame($builtin, CompanionOrders::withPolicy($builtin, $empty));

        $policy = CompanionOrders::policyFor([
            'enabled' => true,
            'label' => 'Nap',
            'summary' => 'Rest in a nearby bed.',
            'description' => 'Only when the player asks you to take a nap now.',
            'bed' => 'Bedroll',
        ], true, CompanionOrders::SLEEP_ACTION);
        $this->assertNotNull($policy);
        $row = CompanionOrders::withPolicy($builtin, $policy);
        $this->assertSame('go_to_sleep', $row['name']);
        $this->assertSame('Rest in a nearby bed.', $row['summary']);
        $this->assertSame('Only when the player asks you to take a nap now.', $row['description']);
        $this->assertArrayNotHasKey('label', $row);
        $this->assertArrayNotHasKey('bed', $row);
        $this->assertSame('Rest in a nearby bed.', DialogueActions::summarized([$row])[0]['description']);
        $resolved = DialogueActions::resolvable([$row]);
        $this->assertSame('go_to_sleep', $resolved[0]['name']);
        $this->assertSame('Only when the player asks you to take a nap now.', $resolved[0]['description']);

        $disabled = CompanionOrders::policyFor(['enabled' => false], true, CompanionOrders::SLEEP_ACTION);
        $this->assertNotNull($disabled);
        $this->assertFalse($disabled['enabled']);
        $withoutSleep = CompanionOrders::sleepRowsForOffer($orders, $disabled);
        $this->assertSame(['follow_player', 'wait_here', 'end_order', 'take_seat'], array_column($withoutSleep, 'name'));
        $this->assertSame(
            ['follow_player', 'wait_here', 'end_order', 'take_seat'],
            array_column(CompanionOrders::sleepRowsForOffer($orders, null), 'name')
        );
        $waitDisabled = CompanionOrders::policyFor(['enabled' => false], true);
        $this->assertSame(
            ['follow_player', 'end_order', 'take_seat', 'go_to_sleep'],
            array_column(CompanionOrders::rowsForOffer($orders, $waitDisabled), 'name')
        );
        $this->assertNull(CompanionOrders::policyFor(['enabled' => 'false'], true, CompanionOrders::SLEEP_ACTION));
        $this->assertNull(CompanionOrders::policyFor(null, true, CompanionOrders::SLEEP_ACTION));
        $this->assertSame(
            $builtin['description'],
            CompanionOrders::policyFor(['description' => "Sleep\nhere"], true, CompanionOrders::SLEEP_ACTION)['description']
        );
        $bedOnly = ['action' => 'go_to_sleep', 'bed' => 'Bedroll'];
        $this->assertFalse(CompanionOrders::seatReplyHasArguments($bedOnly));
        $this->assertTrue(CompanionOrders::sleepReplyHasArguments($bedOnly));

        try {
            ActionMetadata::checkEdit($definition, ['max_price' => 1], []);
            $this->fail('Accepted a price cap on go_to_sleep.');
        } catch (InvalidArgumentException) {
            $this->addToAssertionCount(1);
        }
        try {
            ActionMetadata::checkEdit($definition, ['protocol_name' => 'sleep'], []);
            $this->fail('Accepted a new wire name for go_to_sleep.');
        } catch (InvalidArgumentException) {
            $this->addToAssertionCount(1);
        }
        try {
            ActionMetadata::checkEdit($definition, ['bed' => 'Bedroll'], []);
            $this->fail('Accepted an undeclared field on go_to_sleep.');
        } catch (InvalidArgumentException) {
            $this->addToAssertionCount(1);
        }
        $parsed = ActionMetadataEditor::readBody(
            '{"changes":[{"owner":"core","id":"go_to_sleep","expected_revision":0,"set":{"enabled":false,"summary":"Rest now."},"reset":[]}]}',
            ['kind' => 'batch']
        );
        $this->assertSame('go_to_sleep', $parsed[0]['id']);
        $this->assertFalse($parsed[0]['set']['enabled']);
        $this->assertSame('Rest now.', $parsed[0]['set']['summary']);
    }

    /**
     * @return array{owner: string, id: string, protocol_name: string, scopes: list<string>, fields: array<string, array<string, mixed>>}
     */
    private function definition(): array
    {
        $definition = ActionMetadata::definition(ActionMetadata::OWNER, ConfirmedTrading::ACTION);
        $this->assertNotNull($definition);

        return $definition;
    }
}

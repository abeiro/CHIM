<?php

/**
 * Checks which relationship output receipts the spoken report accepts: full audio and, without TTS, a whole subtitle.
 *
 * Nothing here touches a database.
 */
declare(strict_types=1);

namespace Chim\Tests\Workers;

use Chim\Workers\Relationships\RelationshipOutputReceipt;
use PHPUnit\Framework\TestCase;

final class RelationshipOutputReceiptTest extends TestCase
{
    private const GRANT = '024ca610-2edd-4333-9803-d5b1b217c34c';

    /** Builds a spoken report with the given relationship outcome. */
    private function body(mixed $outcome): array
    {
        return [
            'type' => 'dialogue.spoken', 'status' => 'spoken', 'message_id' => 42,
            'playthrough_id' => '563b2e1d-1f52-4992-a313-37a004f444c5', 'session_id' => '81ed6684-ba16-45a5-81ba-379617ccfb38',
            'request_id' => 'fb12b30a-f949-4797-8dc2-a9ff31b795e1', 'chain_id' => '0fbf690c-cf73-4a55-b83d-ba1f3dee3c14',
            'relationship_output' => ['version' => 1, 'outcome' => $outcome, 'grant' => self::GRANT],
        ];
    }

    /** Full audio and a whole subtitle are both proof that the player took in the line. */
    public function testAudioAndSubtitleOutcomesAreAccepted(): void
    {
        $audio = RelationshipOutputReceipt::fromSpoken($this->body('audio_completed'));
        $subtitle = RelationshipOutputReceipt::fromSpoken($this->body('subtitle_completed'));

        self::assertNotNull($audio);
        self::assertSame(RelationshipOutputReceipt::AUDIO, $audio->outcome);
        self::assertNotNull($subtitle);
        self::assertSame(RelationshipOutputReceipt::SUBTITLE, $subtitle->outcome);
        self::assertSame(self::GRANT, $subtitle->grant);
    }

    /** Any other outcome, or a report that is not spoken, gives no proof. */
    public function testOtherOutcomesAreRefused(): void
    {
        foreach (['interrupted', 'skipped', 'none', '', null, 1] as $outcome) {
            self::assertNull(RelationshipOutputReceipt::fromSpoken($this->body($outcome)));
        }
        $interrupted = ['status' => 'interrupted'] + $this->body('subtitle_completed');
        self::assertNull(RelationshipOutputReceipt::fromSpoken($interrupted));
    }
}

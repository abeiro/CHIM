<?php

/**
 * tts(): lets a plugin voice a line with the user's TTS connectors (API 1.8). Needs the "tts.call" permission.
 *
 * Lines use the speaker's own voice, connector and voice filter, as core's dialogue does, and pass the tts.text hook.
 * Synthesis blocks until the audio is made, so call it in workers, routes and deferred hooks, never in a filter the
 * game waits on.
 */
declare(strict_types=1);

namespace Chevo\Managers\PluginManager\Api;

interface TtsService
{
    /**
     * Voices one line and returns its audio file in chevo's dialogue audio cache, or null when no voice could be made.
     *
     * $speaker is a character id or GameService::NARRATOR (the shipped narrator's voice). $text is 1 to 500
     * characters. file is the cache file name the game fetches, as in dialogue results; path is where chevo keeps it.
     *
     * @return array{file: string, path: string, bytes: int}|null
     * @throws \InvalidArgumentException When the speaker or the text is not acceptable.
     */
    public function synthesize(int|string $speaker, string $text): ?array;

    /**
     * Speaks one fixed line in game without the LLM; the same as game()->say().
     *
     * @param array{delay_seconds?: int, voice?: bool} $options
     * @throws \InvalidArgumentException When the speaker, the text or an option is not acceptable.
     */
    public function speak(int|string $speaker, string $text, array $options = []): bool;
}

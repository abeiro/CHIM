<?php

/**
 * Writes the sentence that tells an NPC how long ago it last talked to someone, in one of five languages.
 *
 * Game time is counted in gamets; one gamets is 0.00864 game seconds, as in
 * the old server. The thresholds are those of Time Awareness 2.0:
 *
 * - first talk under 20 game minutes ago: "talks to ... for the first time"
 * - first talk under one game hour ago: "spoke for the first time less than one hour ago"
 * - last talk under min_hours ago: nothing
 * - under 72 hours: "N hours ago"; under 15 days: "N days ago";
 *   under 31 days: "a few weeks ago"; under 366 days: "a few months ago";
 *   otherwise "years ago".
 */
declare(strict_types=1);

namespace Chim\TimeAwareness;

final class TimeText
{
    public const GAME_SECONDS_PER_GAMETS = 0.00864;

    private const TEXTS = [
        'en' => [
            'first_time' => '{npc} talks to {speaker} for the first time.',
            'first_time_1h' => '{npc} and {speaker} spoke for the first time less than one hour ago.',
            'hours' => '{npc} and {speaker} last spoke {n} hours ago.',
            'days' => '{npc} and {speaker} last spoke {n} days ago.',
            'weeks' => '{npc} and {speaker} last spoke a few weeks ago.',
            'months' => '{npc} and {speaker} last spoke a few months ago.',
            'years' => '{npc} and {speaker} last spoke years ago.',
        ],
        'es' => [
            'first_time' => '{npc} habla con {speaker} por primera vez.',
            'first_time_1h' => '{npc} y {speaker} hablaron por primera vez hace menos de una hora.',
            'hours' => '{npc} y {speaker} hablaron hace {n} horas.',
            'days' => '{npc} y {speaker} hablaron hace {n} días.',
            'weeks' => '{npc} y {speaker} hablaron hace unas semanas.',
            'months' => '{npc} y {speaker} hablaron hace unos meses.',
            'years' => '{npc} y {speaker} hablaron hace años.',
        ],
        'de' => [
            'first_time' => '{npc} spricht zum ersten Mal mit {speaker}.',
            'first_time_1h' => '{npc} und {speaker} haben zum ersten Mal vor weniger als einer Stunde gesprochen.',
            'hours' => '{npc} und {speaker} haben vor {n} Stunden gesprochen.',
            'days' => '{npc} und {speaker} haben vor {n} Tagen gesprochen.',
            'weeks' => '{npc} und {speaker} haben vor ein paar Wochen gesprochen.',
            'months' => '{npc} und {speaker} haben vor ein paar Monaten gesprochen.',
            'years' => '{npc} und {speaker} haben vor Jahren gesprochen.',
        ],
        'fr' => [
            'first_time' => '{npc} parle à {speaker} pour la première fois.',
            'first_time_1h' => "{npc} et {speaker} ont parlé pour la première fois il y a moins d'une heure.",
            'hours' => '{npc} et {speaker} ont parlé il y a {n} heures.',
            'days' => '{npc} et {speaker} ont parlé il y a {n} jours.',
            'weeks' => '{npc} et {speaker} ont parlé il y a quelques semaines.',
            'months' => '{npc} et {speaker} ont parlé il y a quelques mois.',
            'years' => '{npc} et {speaker} ont parlé il y a plusieurs années.',
        ],
        'pl' => [
            'first_time' => '{npc} rozmawia po raz pierwszy z {speaker}.',
            'first_time_1h' => '{npc} i {speaker} rozmawiali po raz pierwszy mniej niż godzinę temu.',
            'hours' => '{npc} i {speaker} rozmawiali {n} godzin temu.',
            'days' => '{npc} i {speaker} rozmawiali {n} dni temu.',
            'weeks' => '{npc} i {speaker} rozmawiali kilka tygodni temu.',
            'months' => '{npc} i {speaker} rozmawiali kilka miesięcy temu.',
            'years' => '{npc} i {speaker} rozmawiali lata temu.',
        ],
    ];

    /**
     * Returns the sentence for a pair that talked before, or null when nothing should be said.
     *
     * @param int $firstGamets When they first talked.
     * @param int $lastGamets When they last talked.
     * @param int $nowGamets The game time of the dialogue being prepared.
     * @param int $minHours Below this many game hours since the last talk, nothing is said.
     * @param string $language One of en, es, de, fr, pl; anything else falls back to en.
     */
    public static function describe(
        int $firstGamets,
        int $lastGamets,
        int $nowGamets,
        string $npc,
        string $speaker,
        int $minHours,
        string $language,
    ): ?string {
        if ($nowGamets < $lastGamets || $nowGamets < $firstGamets) {
            // A loaded save can be older than the stored talk until the NPC row is restored.
            return null;
        }
        $sinceFirst = self::seconds($nowGamets - $firstGamets);
        $sinceLast = self::seconds($nowGamets - $lastGamets);
        $hours = (int) floor($sinceLast / 3600);
        $days = (int) floor($sinceLast / 86400);

        $key = match (true) {
            $sinceFirst < 1200 => 'first_time',
            $sinceFirst < 3600 => 'first_time_1h',
            $hours < $minHours => null,
            $hours < 72 => 'hours',
            $days < 15 => 'days',
            $days < 31 => 'weeks',
            $days < 366 => 'months',
            default => 'years',
        };
        if ($key === null) {
            return null;
        }

        $texts = self::TEXTS[$language] ?? self::TEXTS['en'];

        return strtr($texts[$key], [
            '{npc}' => $npc,
            '{speaker}' => $speaker,
            '{n}' => (string) ($key === 'hours' ? $hours : $days),
        ]);
    }

    /**
     * Converts a gamets difference into game seconds.
     */
    public static function seconds(int $gamets): int
    {
        return (int) floor($gamets * self::GAME_SECONDS_PER_GAMETS);
    }
}

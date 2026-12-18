<?php

/**
 * Turns the per-playthrough wait-diary grants into the NPC's own Auto Diary settings.
 *
 * Automatic NPC diaries now follow three settings for every playthrough: diary.auto.enabled (Auto Diary, the master
 * switch), diary.auto.wait (party waits, the old party_wait grant) and diary.auto.nearby (waits and sleeps the NPC is
 * near, the old nearby_wait and nearby_sleep grants). The writer no longer reads core_wait_diary_consent, so each NPC
 * with a grant in any playthrough gets its own settings, and keeps writing:
 *
 * - An NPC whose own Auto Diary is already On wrote every kind before, so it is left alone.
 * - Otherwise its own Auto Diary is set On. When its previous Auto Diary value surely resolved to Off (its own value is
 *   Off; or its assigned profile stores Off and the follower profile does not store On; or neither its assigned profile
 *   nor NPC Defaults, the follower profile, the legacy fallback profile or Global stores On), Auto Diary Wait and Nearby waits & sleeps are set to exactly the kinds it had grants for. Otherwise
 *   the inherited value cannot be read here, so the two are left to inherit (On by default): the NPC loses nothing it
 *   wrote, and may gain a kind it had no grant for. Nearby waits & sleeps covers both nearby kinds, so an NPC granted
 *   only one of them now writes both.
 *
 * The grants stay in their table, unread. Fresh installs have none. Running it again changes nothing, since every NPC
 * it changed then has its own Auto Diary On.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270225090000 extends AbstractMigration
{
    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Turn per-playthrough wait-diary grants into the NPC\'s own Auto Diary settings';
    }

    /**
     * Sets each granted NPC's own Auto Diary settings, as described above.
     */
    public function up(Schema $schema): void
    {
        // Auto Diary saved as On in the follower profile, which applies over an NPC's own profile while it is in the party.
        $followerOn = (bool) $this->connection->fetchOne(
            "SELECT EXISTS (SELECT 1 FROM core_profiles p WHERE p.metadata -> 'settings' -> 'diary.auto.enabled' = 'true'::jsonb"
            . " AND p.id::text = (SELECT config_value #>> '{}' FROM core_config_setting WHERE config_key = 'profiles.follower_profile_id'))"
        );
        // ... or in Global or another profile any NPC can inherit from: NPC Defaults and the legacy fallback profile.
        $sharedOn = $followerOn || (bool) $this->connection->fetchOne(
            "SELECT EXISTS (SELECT 1 FROM core_config_setting WHERE config_key = 'diary.auto.enabled' AND config_value = 'true'::jsonb)"
            . " OR EXISTS (SELECT 1 FROM core_profiles p WHERE p.metadata -> 'settings' -> 'diary.auto.enabled' = 'true'::jsonb AND ("
            . 'p.settings_role IS NOT NULL'
            . " OR p.id::text = (SELECT config_value ->> 'profile_id' FROM core_config_setting WHERE config_key = 'profiles.legacy_fallback')))"
        );
        // The kinds are set exactly when the NPC's previous Auto Diary surely resolved to Off, as described above.
        $assigned = "(SELECT a.metadata -> 'settings' -> 'diary.auto.enabled' FROM core_profiles a WHERE a.id = n.profile_id)";
        $exact = "n.metadata -> 'settings' -> 'diary.auto.enabled' = 'false'::jsonb"
            . ($followerOn ? '' : " OR {$assigned} = 'false'::jsonb")
            . ($sharedOn ? '' : " OR {$assigned} IS DISTINCT FROM 'true'::jsonb");
        $this->addSql(
            "UPDATE core_npc n SET metadata = jsonb_set(COALESCE(n.metadata, '{}'::jsonb), '{settings}', "
            . "(CASE WHEN jsonb_typeof(n.metadata -> 'settings') = 'object' THEN n.metadata -> 'settings' ELSE '{}'::jsonb END) "
            . "|| CASE WHEN COALESCE({$exact}, FALSE) THEN jsonb_build_object('diary.auto.enabled', true, 'diary.auto.wait', g.party, 'diary.auto.nearby', g.nearby) "
            . "ELSE jsonb_build_object('diary.auto.enabled', true) END) "
            . "FROM (SELECT character_id, bool_or(scope = 'party_wait') AS party, bool_or(scope <> 'party_wait') AS nearby "
            . 'FROM core_wait_diary_consent GROUP BY character_id) g '
            . "WHERE n.character_id = g.character_id AND (n.metadata -> 'settings' -> 'diary.auto.enabled') IS DISTINCT FROM 'true'::jsonb"
        );
    }

    /**
     * Leaves the settings as they are: they are ordinary NPC settings a user can change.
     */
    public function down(Schema $schema): void
    {
    }
}

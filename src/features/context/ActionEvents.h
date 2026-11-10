// What the player and nearby NPCs do, reported to the server as npc.action and player.action
// context events: weapons, shouts, deaths, combat, bleedout, sleep and wait, spells, furniture,
// locks, fast travel, transformations and items the player picks up from the world (book reads are sent by features/books/BookReads). The server stores the payload as is, so each
// action carries a plain-words description next to its identifier.

#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <string>
#include <unordered_map>

namespace chim {
    // Turns game events into actions. Every method runs on the game's main thread.
    class ActionEvents {
    public:
        // Repeats of the same action by the same actor within these windows are dropped.
        static constexpr auto COMBAT_REPEAT = std::chrono::seconds(10);
        static constexpr auto SPELL_REPEAT = std::chrono::seconds(10);
        static constexpr auto FURNITURE_REPEAT = std::chrono::seconds(30);
        static constexpr auto PICK_UP_REPEAT = std::chrono::seconds(2);
        // A lock that changes this close to the player is taken as opened by the player.
        static constexpr float LOCK_REACH = 300.0f;

        // argActor finished drawing (argDrawn) or sheathing argWeapon.
        static void onWeapon(RE::Actor* argActor, RE::TESForm* argWeapon, bool argDrawn);

        // argActor released a shout (argShout may be the shout or its spell).
        static void onShout(RE::Actor* argActor, RE::TESForm* argShout);

        // argVictim is dying, killed by argKiller (may be null).
        static void onDeath(RE::Actor* argVictim, RE::Actor* argKiller);

        // argActor entered (argStarted) or left combat; argTarget is its opponent when known.
        static void onCombat(RE::Actor* argActor, RE::Actor* argTarget, bool argStarted);

        // argActor fell to the ground, nearly unconscious.
        static void onBleedout(RE::Actor* argActor);

        // The player went to sleep (argStarted) or woke up; argInterrupted when woken early.
        static void onSleep(bool argStarted, bool argInterrupted);

        // The player started (argStarted) or stopped waiting; argInterrupted when stopped early.
        static void onWait(bool argStarted, bool argInterrupted);

        // argCaster cast the spell argSpellId.
        static void onSpellCast(RE::Actor* argCaster, RE::FormID argSpellId);

        // argActor started (argEntered) or stopped using argFurniture (chair, bed, workbench...).
        static void onFurniture(RE::Actor* argActor, RE::TESObjectREFR* argFurniture, bool argEntered);

        // argObject's lock changed; reported when it is now open and next to the player.
        static void onLockChanged(RE::TESObjectREFR* argObject);

        // The player fast-travelled for argHours of game time.
        static void onFastTravel(float argHours);

        // argActor changed race (werewolf, vampire lord and back).
        static void onRaceSwitched(RE::Actor* argActor);

        // The player picked up argCount of the item argItemId from the world.
        static void onItemPickedUp(RE::FormID argItemId, std::int32_t argCount);

    private:
        // True for the player and for NPCs the plugin manages within [Context] ListenDistance of the
        // player: actions of NPCs the player cannot see are not worth the server's context.
        static bool isTracked(RE::Actor* argActor);

        // True when argActor did argAction less than argWindow ago; otherwise records it now.
        static bool isRepeat(RE::Actor* argActor, const std::string& argAction, std::chrono::seconds argWindow);

        // "The player" for the player, the display name for anyone else.
        static std::string nameOf(RE::TESObjectREFR* argReference);

        // Sends player.action when argActor is the player and npc.action otherwise, with argActor as
        // actor and argTarget (optional) as target. argDetails gets the action and description added.
        static void sendAction(RE::Actor* argActor, const std::string& argAction, const std::string& argDescription,
            nlohmann::json argDetails = nlohmann::json::object(), RE::Actor* argTarget = nullptr);

        // Last time each actor + action was sent, for isRepeat. Only the game thread uses it.
        static inline std::unordered_map<std::string, std::chrono::steady_clock::time_point> lastSent;
    };
}

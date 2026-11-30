// Actor condition reading. See ActorCondition.h.

#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"

#include <Windows.h>

#include <cmath>

namespace chim {
    ActorConditionReading ActorCondition::read(RE::Actor* argActor, bool argWithMagicka) {
        // Actor values are engine data, so they are read only on the main thread, and only from an actor
        // the game still keeps in the world; anything else is left unknown rather than guessed.
        ActorConditionReading reading;
        if (!onMainThread() || !argActor || argActor->IsDeleted() || argActor->IsDisabled() || argActor->IsDead() || !argActor->Is3DLoaded()) {
            return reading;
        }
        // An actor without an AI process is not set up to report its values; GetActorRuntimeData keeps
        // the field's offset right on SE, AE and VR.
        if (!argActor->GetActorRuntimeData().currentProcess) {
            return reading;
        }
        reading.health = readValue(argActor, RE::ActorValue::kHealth);
        reading.stamina = readValue(argActor, RE::ActorValue::kStamina);
        if (argWithMagicka) {
            reading.magicka = readValue(argActor, RE::ActorValue::kMagicka);
        }
        return reading;
    }

    std::optional<ActorVoiceState> ActorCondition::readVoiceState(RE::Actor* argActor) {
        // Same gates as read(), except that a dead actor is kept: being dead is one of the resting states.
        if (!onMainThread() || !argActor || argActor->IsDeleted() || argActor->IsDisabled() || !argActor->Is3DLoaded() ||
            !argActor->GetActorRuntimeData().currentProcess) {
            return std::nullopt;
        }
        const auto* state = argActor->AsActorState();
        if (!state) {
            return std::nullopt;
        }
        ActorVoiceState reading;
        if (const auto* race = argActor->GetRace()) {
            reading.form = formOf(*race);
        }
        // Combat, or an attack in progress (any melee, bow or bash phase); idle is the only other value.
        reading.inCombat = argActor->IsInCombat() || state->GetAttackState() != RE::ATTACK_STATE_ENUM::kNone;
        reading.sneaking = argActor->IsSneaking();
        // Resting means dead, unconscious or asleep. Going to bed and waking up do not count; Rechat's own
        // resting test in DialogueResults is broader and kept as it is.
        reading.resting = argActor->IsDead() || state->IsUnconscious() || state->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSleeping;
        return reading;
    }

    std::optional<std::uint16_t> ActorCondition::readLevel(RE::Actor* argActor) {
        // Use the actor's scaled level from the game and leave unreadable actors out of the comparison.
        if (!onMainThread() || !argActor || argActor->IsDeleted() || argActor->IsDisabled() ||
            argActor->IsDead() || !argActor->Is3DLoaded() || !argActor->GetActorRuntimeData().currentProcess) {
            return std::nullopt;
        }
        const auto level = argActor->GetLevel();
        if (level == 0) {
            return std::nullopt;
        }
        return level;
    }

    ActorForm ActorCondition::formOf(const RE::TESRace& argRace) {
        // The stock beast races are looked up by their plugin and local FormID, read from the installed
        // stock plugins: WerewolfBeastRace is 0x0CDD84 in Skyrim.esm and DLC1VampireBeastRace is 0x00283A
        // in Dawnguard.esm. The lookup resolves the load-order index, so a missing plugin or a form of
        // another type gives nullptr and the race reads as Normal. Names and editor IDs are never used.
        constexpr RE::FormID WEREWOLF_RACE_LOCAL_ID = 0x0CDD84;
        constexpr RE::FormID VAMPIRE_LORD_RACE_LOCAL_ID = 0x00283A;
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return ActorForm::Normal;
        }
        if (data->LookupForm<RE::TESRace>(WEREWOLF_RACE_LOCAL_ID, "Skyrim.esm") == &argRace) {
            return ActorForm::Werewolf;
        }
        if (data->LookupForm<RE::TESRace>(VAMPIRE_LORD_RACE_LOCAL_ID, "Dawnguard.esm") == &argRace) {
            return ActorForm::VampireLord;
        }
        return ActorForm::Normal;
    }

    // FIXME: this check is too strict and has broken CHIM on many setups other than the one it was tested on.
    // - It only accepts RE::Main::threadID or a CHIM GameTask. Anything else returns false and the caller silently
    //   does nothing: no log, no failure report, no receipt.
    // - Papyrus Tweaks with [Experimental] bSpeedUpNativeCalls = true runs CHIM's Papyrus natives (CHIM_Functions.*)
    //   directly on the Papyrus VM thread. Every native that calls this check then fails, always. Seen with inspect:
    //   CHIM_Helpers.InspectTarget calls inspectApproachCurrent -> DialogueActions::isInspectCurrent -> false, the
    //   helper returns at CHIM_Helpers.psc:109 and the NPC never walks, looks or reports. Come Closer, Equip, Toast and
    //   the other helpers use the same pattern.
    // - SKSE's game-safe dispatch can also run on an engine job thread (see GameTask.h), which is why GameTask needed
    //   its own exception; other mods that move work between threads hit the same wall.
    // - The same check already froze the game on load twice on such a setup: InteractView::onGameEnding and
    //   CarriageDestinations::noteStockFerryActivity re-queued themselves through AddTask whenever it returned false,
    //   and since it was also false inside the task the SKSE queue never emptied (fixed by 30c0a72 and 07a7399,
    //   which added the GameTask mark). Any caller that re-queues itself on false can hang the game the same way,
    //   and a later freeze right after a menu opened is still unexplained. Never re-queue on false.
    // - ActorEffects, ActorSpells and GuardBounty still test Main::threadID directly and always refuse on such setups.
    // There are ~200 call sites. Before adding more, evaluate how much of this is really needed:
    // - A Papyrus native already runs while the VM holds the engine in a state where vanilla natives read and write
    //   actors, so a read from that context is no less safe than what Papyrus itself does. That context should count.
    // - Pure reads (actor values, names, positions) are what vanilla natives do from the VM thread every frame; only
    //   writes that must happen on Main (AI packages, equips, menu calls) need marshalling, and those should go
    //   through SKSE's task interface instead of being refused.
    // - Whatever stays refused must log once and report failure to the server, never return silently.
    bool ActorCondition::onMainThread() {
        // Callers are meant to run on the game thread, but that is not proven for every path (only a
        // typed dialogue line has been seen to). This check makes sure of it before any value is read,
        // so a call from another thread reads nothing instead of racing the engine. A task queued through
        // GameTask also counts: SKSE runs it in its game-safe dispatch, which on some setups is an engine
        // job thread other than Main::threadID (see GameTask.h).
        //
        // KNOWN PROBLEM (needs evaluation): this strict thread-id check has caused many silent failures
        // on setups other than the one it was developed on. It is called from about 200 places in 58
        // files, and every caller treats false as "do nothing". Known cases:
        // - Papyrus Tweaks with bSpeedUpNativeCalls = true (Data/SKSE/Plugins/PapyrusTweaks.ini) runs
        //   CHIM's Papyrus natives on a VM thread instead of the main thread. CHIM_Functions is not in
        //   its sScriptClassExclusions, so for example inspectApproachCurrent() returns false and
        //   CHIM_Helpers.InspectTarget stops right after "start", with no failure and no receipt. With
        //   that setting on, every CHIM native that goes through this check fails the same way.
        // - SKSE task dispatch on some setups runs on an engine job thread, which is why the
        //   GameTask::isRunning() exception below had to be added.
        // It has to be decided per caller whether the guard is really needed (many callers only compare
        // tokens or ids under CHIM's own mutex and read no engine state), whether calls that do read
        // engine state should be marshalled to the game thread with GameTask instead of refused, and
        // every refusal should at least log.
        if (GameTask::isRunning()) {
            return true;
        }
        const auto* main = RE::Main::GetSingleton();
        return main && main->threadID != 0 && main->threadID == ::GetCurrentThreadId();
    }

    std::optional<ConditionValue> ActorCondition::readValue(RE::Actor* argActor, RE::ActorValue argValue) {
        // The maximum is the permanent value plus the temporary modifier (such as a Fortify effect).
        // This is the best estimate CommonLibSSE-NG offers; it has not yet been compared with the HUD
        // bars in game. The current amount is kept as the game reports it, even when it is negative or
        // above the maximum; only numbers that are not finite, and a maximum not above zero, are refused.
        auto*       owner = argActor->AsActorValueOwner();
        const float current = owner->GetActorValue(argValue);
        const float maximum = owner->GetPermanentActorValue(argValue) + argActor->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, argValue);
        if (!std::isfinite(current) || !std::isfinite(maximum) || maximum <= 0.0f) {
            return std::nullopt;
        }
        return ConditionValue{current, maximum};
    }
}

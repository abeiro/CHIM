// Actor condition reading. See ActorCondition.h.

#include "skyrim/ActorCondition.h"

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

    bool ActorCondition::onMainThread() {
        // Callers are meant to run on the game thread, but that is not proven for every path (only a
        // typed dialogue line has been seen to). This check makes sure of it before any value is read,
        // so a call from another thread reads nothing instead of racing the engine.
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

// Reads an actor's health, stamina and magicka into plain numbers that can leave the game thread. Any
// feature that needs to know how an actor is doing uses it (dialogue requests today); it knows nothing
// about how the result is sent.

#pragma once

#include <optional>

namespace chim {
    // One actor value as the game reported it: the current amount and the largest it can be now.
    struct ConditionValue {
        float current = 0.0f;
        float maximum = 0.0f;
    };

    // What could be read of one actor. A value left empty is unknown, never zero or full.
    struct ActorConditionReading {
        std::optional<ConditionValue> health;
        std::optional<ConditionValue> stamina;
        std::optional<ConditionValue> magicka;
    };

    // Reads actor conditions.
    class ActorCondition {
    public:
        // Reads argActor's health and stamina, and its magicka when argWithMagicka is true. Nothing is
        // read, and every value stays unknown, unless this runs on the engine's main thread and the
        // actor is present, enabled, not deleted, alive, loaded and has an AI process (currentProcess).
        // A value whose current amount is not finite, or whose maximum is not finite and above zero, is
        // unknown too.
        static ActorConditionReading read(RE::Actor* argActor, bool argWithMagicka);

        // True only on the thread the engine names as its main thread (RE::Main::threadID).
        static bool onMainThread();

    private:
        // One value of an actor known to be readable, or nothing when its numbers cannot be trusted.
        static std::optional<ConditionValue> readValue(RE::Actor* argActor, RE::ActorValue argValue);
    };
}

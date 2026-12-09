// The player's aimed-at reference. See Crosshair.h.

#include "skyrim/Crosshair.h"

namespace chim {
    RE::ObjectRefHandle Crosshair::targetHandle(const RE::CrosshairPickData* argPick) {
        // SE/AE: the one crosshair target at +0x04.
        if (!argPick) {
            return {};
        }
        if (!REL::Module::IsVR()) {
            return argPick->target;
        }
        // VR replaces the three single handles at +0x04, +0x08 and +0x0C with one target per device in the
        // order left controller, right controller, headset (CommonLibVR's CrosshairPickData::target[3]). The
        // flat member names land on those three handles, so they are read here under their VR meaning.
        const RE::ObjectRefHandle& left = argPick->target;
        const RE::ObjectRefHandle& right = argPick->targetActor;
        const RE::ObjectRefHandle& headset = argPick->grabPickRef;
        for (const auto* handle : {&right, &headset, &left}) {
            if (handle->get()) {
                return *handle;
            }
        }
        return {};
    }

    RE::NiPointer<RE::TESObjectREFR> Crosshair::target(const RE::CrosshairPickData* argPick) {
        // The handle above, resolved once; a stale handle reads as nothing.
        return targetHandle(argPick).get();
    }
}

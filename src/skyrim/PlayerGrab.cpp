// The object the player holds. See PlayerGrab.h.

#include "skyrim/PlayerGrab.h"

#include <spdlog/spdlog.h>

#include <atomic>

namespace chim {
    namespace {
        // HIGGS answers this SKSE message, sent to the plugin named "HIGGS", by filling in a function that
        // returns its API object for a revision number. Message number and layout are from HIGGS's public
        // header include/higgsinterface001.h.
        struct HiggsMessage {
            static constexpr std::uint32_t GET_INTERFACE = 0xF9279A57;
            void* (*getApiFunction)(unsigned int argRevision) = nullptr;
        };

        // Revision 1 of the HIGGS API, declared up to the one call used here. The first nine slots have
        // kept this order since the API was published (HIGGS, February 2021); later slots are not declared
        // because they are never called. Slots 1 to 7 are only placeholders that keep the order.
        struct HiggsApi {
            virtual unsigned int buildNumber() = 0;              // 0 GetBuildNumber
            virtual void unusedPulledCallback(void*) = 0;        // 1 AddPulledCallback
            virtual void unusedGrabbedCallback(void*) = 0;       // 2 AddGrabbedCallback
            virtual void unusedDroppedCallback(void*) = 0;       // 3 AddDroppedCallback
            virtual void unusedStashedCallback(void*) = 0;       // 4 AddStashedCallback
            virtual void unusedConsumedCallback(void*) = 0;      // 5 AddConsumedCallback
            virtual void unusedCollisionCallback(void*) = 0;     // 6 AddCollisionCallback
            virtual void unusedGrabObject(void*, bool) = 0;      // 7 GrabObject
            virtual RE::TESObjectREFR* grabbedObject(bool argLeft) = 0;  // 8 GetGrabbedObject
        };

        // Set once at kPostPostLoad on VR, before any game thread asks.
        std::atomic<HiggsApi*> higgs{nullptr};

        // The object HIGGS reports in one hand, held as a reference so it cannot vanish while it is read.
        RE::NiPointer<RE::TESObjectREFR> heldIn(HiggsApi& argApi, bool argLeft) {
            auto* ref = argApi.grabbedObject(argLeft);
            if (!ref) {
                return {};
            }
            // The pointer is only trusted through its handle: a deleted or replaced reference reads as nothing.
            return ref->GetHandle().get();
        }
    }

    void PlayerGrab::connect() {
        // Only VR has hands. HIGGS registers its listener while plugins load, so it can answer after PostLoad.
        if (!REL::Module::IsVR() || higgs.load()) {
            return;
        }
        const auto* messaging = SKSE::GetMessagingInterface();
        if (!messaging) {
            spdlog::warn("vr_hands_unavailable reason=no_messaging");
            return;
        }
        HiggsMessage message;
        messaging->Dispatch(HiggsMessage::GET_INTERFACE, &message, sizeof(HiggsMessage*), "HIGGS");
        if (!message.getApiFunction) {
            spdlog::info("vr_hands_unavailable reason=higgs_not_loaded held_items=off");
            return;
        }
        auto* api = static_cast<HiggsApi*>(message.getApiFunction(1));
        if (!api) {
            spdlog::warn("vr_hands_unavailable reason=higgs_refused_revision revision=1");
            return;
        }
        higgs = api;
        spdlog::info("vr_hands_connected source=higgs build={}", api->buildNumber());
    }

    PlayerGrab::Held PlayerGrab::held() {
        // SE/AE: the engine's own grab-key hold. VR: whatever HIGGS has in either hand.
        if (!REL::Module::IsVR()) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            return player ? Held{player->GetGrabbedRef(), Hand::FLAT} : Held{};
        }
        auto* api = higgs.load();
        if (!api) {
            return {};
        }
        if (auto ref = heldIn(*api, false)) {
            return {ref, Hand::RIGHT};
        }
        if (auto ref = heldIn(*api, true)) {
            return {ref, Hand::LEFT};
        }
        return {};
    }

    std::array<RE::NiPointer<RE::TESObjectREFR>, 2> PlayerGrab::heldRefs() {
        // Read once per caller, so a scan compares every reference against the same hands.
        if (!REL::Module::IsVR()) {
            return {held().ref, {}};
        }
        auto* api = higgs.load();
        if (!api) {
            return {};
        }
        return {heldIn(*api, false), heldIn(*api, true)};
    }

    bool PlayerGrab::holds(const RE::TESObjectREFR* argRef) {
        // Both VR hands are checked, so an object passed from one hand to the other still counts as held.
        const auto refs = heldRefs();
        return argRef && (refs[0].get() == argRef || refs[1].get() == argRef);
    }

    const char* PlayerGrab::handName(Hand argHand) {
        // Log text only.
        switch (argHand) {
            case Hand::LEFT:
                return "left";
            case Hand::RIGHT:
                return "right";
            default:
                return "flat";
        }
    }
}

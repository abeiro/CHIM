// ConversationManners implementation. See ConversationManners.h.

#include "features/dialogue/ConversationManners.h"

#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/narrator/NarratorDialogue.h"
#include "features/speech/SpeakerManager.h"
#include "features/speech/VanillaVoiceMute.h"
#include "skyrim/GameTask.h"
#include "skyrim/Papyrus.h"
#include "skyrim/SpeakerEligibility.h"

#include <spdlog/spdlog.h>

namespace chim {
    void ConversationManners::onPlayerUpdate(RE::PlayerCharacter& argPlayer) {
        // 1. A new load only records the current state. 2. Entering combat cancels once. 3. The next
        //    entry counts only after combat has stayed over for COMBAT_REARM.
        const auto ready = LoadEpoch::ready();
        const bool fighting = argPlayer.IsInCombat();
        if (ready != epoch) {
            epoch = ready;
            inCombat = fighting;
            calmSince.reset();
            addressed = 0;
            return;
        }
        if (!ready) {
            return;
        }
        if (!fighting) {
            const auto now = std::chrono::steady_clock::now();
            if (inCombat && !calmSince) {
                calmSince = now;
            } else if (inCombat && now - *calmSince >= COMBAT_REARM) {
                inCombat = false;
            }
            return;
        }
        calmSince.reset();
        if (inCombat) {
            return;
        }
        inCombat = true;
        if (!Config::get().cancelOnPlayerCombat) {
            return;
        }
        spdlog::info("dialogue_stopped_for_combat");
        DialogueRequests::cancelRepliesForCombat();
        DialogueRequests::dropHeldEventComments("combat_started");
        NarratorDialogue::dropPendingAutomatic("combat_started");
    }

    void ConversationManners::giveAttention(RE::Actor& argListener, const std::string& argChainId) {
        // The vanilla voice goes first, which also cuts a vanilla line already running.
        const auto listenerId = argListener.GetFormID();
        if (addressed != listenerId) {
            releaseAttention("new_listener");
        }
        addressed = listenerId;
        addressedChain = argChainId;
        VanillaVoiceMute::hold(&argListener, REPLY_WAIT_SECONDS);
        if (SpeakerEligibility::awake(argListener)) {
            Papyrus::lookAt(&argListener, RE::PlayerCharacter::GetSingleton());
        }
    }

    void ConversationManners::releaseAttention(const char* argReason) {
        // Without a hold left, a reply line has taken over (or the wait ran out) and its own cleanup
        // gives the voice back. An NPC still speaking an earlier line is also left to that cleanup.
        const auto listenerId = addressed;
        addressed = 0;
        if (listenerId == 0 || !VanillaVoiceMute::endHold(listenerId) || SpeakerManager::get().activeSpeaker() == listenerId) {
            return;
        }
        VanillaVoiceMute::unmute(listenerId);
        if (auto* listener = RE::TESForm::LookupByID<RE::Actor>(listenerId)) {
            Papyrus::clearLookAt(listener);
        }
        spdlog::debug("conversation_attention_released actor={:08X} reason={}", listenerId, argReason);
    }

    void ConversationManners::onRequestRefused(const std::string& argChainId) {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            // The reply wait still ends the attention on its own.
            spdlog::warn("conversation_attention_release_skipped reason=no_task_interface");
            return;
        }
        GameTask::add(tasks, [argChainId]() {
            if (addressedChain == argChainId) {
                releaseAttention("request_refused");
            }
        });
    }
}

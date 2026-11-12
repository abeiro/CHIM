// VanillaVoiceMute implementation. See VanillaVoiceMute.h.

#include "features/speech/VanillaVoiceMute.h"

#include <vector>

namespace chim {
    void VanillaVoiceMute::mute(RE::Actor* argActor) {
        // 1. Remember the base's own voice type the first time one of its actors is muted.
        // 2. Swap in the silent voice, then stop a vanilla line the actor already started, because
        //    the swap only keeps the engine from picking new lines.
        if (!argActor || argActor->IsPlayerRef()) {
            return;
        }
        auto* base = argActor->GetActorBase();
        auto* silent = silentVoice();
        if (!base || !silent) {
            return;
        }
        {
            std::lock_guard lock(mutex);
            if (!actors.emplace(argActor->GetFormID(), base->GetFormID()).second) {
                return;
            }
            auto& muted = bases[base->GetFormID()];
            if (muted.speakers++ == 0) {
                muted.originalVoiceId = base->voiceType ? base->voiceType->GetFormID() : 0;
                base->voiceType = silent;
            }
        }
        argActor->PauseCurrentDialogue();
        spdlog::debug("vanilla_voice_muted actor={:08X} base={:08X}", argActor->GetFormID(), base->GetFormID());
    }

    void VanillaVoiceMute::unmute(RE::FormID argActorId) {
        // The base keeps the silent voice while another muted actor still shares it.
        RE::FormID baseId = 0;
        RE::FormID voiceId = 0;
        {
            std::lock_guard lock(mutex);
            const auto actor = actors.find(argActorId);
            if (actor == actors.end()) {
                return;
            }
            baseId = actor->second;
            actors.erase(actor);
            const auto muted = bases.find(baseId);
            if (muted == bases.end() || --muted->second.speakers > 0) {
                return;
            }
            voiceId = muted->second.originalVoiceId;
            bases.erase(muted);
        }
        restoreBase(baseId, voiceId);
        spdlog::debug("vanilla_voice_restored actor={:08X} base={:08X}", argActorId, baseId);
    }

    void VanillaVoiceMute::restoreAll(const char* argReason) {
        // Taken out of the maps under the lock, restored after it.
        std::unordered_map<RE::FormID, MutedBase> restored;
        {
            std::lock_guard lock(mutex);
            restored.swap(bases);
            actors.clear();
        }
        for (const auto& [baseId, muted] : restored) {
            restoreBase(baseId, muted.originalVoiceId);
        }
        if (!restored.empty()) {
            spdlog::info("vanilla_voice_restored_all count={} reason={}", restored.size(), argReason);
        }
    }

    void VanillaVoiceMute::onTopicInfoBegin(RE::TESObjectREFR* argSpeaker) {
        // A line that was already queued when the voice was swapped can still begin; it is cut here.
        if (!argSpeaker) {
            return;
        }
        {
            std::lock_guard lock(mutex);
            if (!actors.contains(argSpeaker->GetFormID())) {
                return;
            }
        }
        argSpeaker->PauseCurrentDialogue();
        spdlog::debug("vanilla_line_stopped actor={:08X}", argSpeaker->GetFormID());
    }

    RE::BGSVoiceType* VanillaVoiceMute::originalVoice(const RE::TESNPC* argBase) {
        // Registration must send the NPC's real voice even when it reads the NPC mid-line.
        if (!argBase) {
            return nullptr;
        }
        {
            std::lock_guard lock(mutex);
            if (const auto muted = bases.find(argBase->GetFormID()); muted != bases.end()) {
                return muted->second.originalVoiceId ? RE::TESForm::LookupByID<RE::BGSVoiceType>(muted->second.originalVoiceId) : nullptr;
            }
        }
        return argBase->voiceType;
    }

    bool VanillaVoiceMute::isSilentVoice(const RE::BGSVoiceType* argVoice) {
        // Compared by pointer: there is a single form.
        return argVoice && argVoice == silentVoice();
    }

    void VanillaVoiceMute::write(SKSE::SerializationInterface& argInterface) {
        // Nothing is written while no NPC is muted; an older plugin skips the record type.
        std::vector<SavedBase> saved;
        {
            std::lock_guard lock(mutex);
            for (const auto& [baseId, muted] : bases) {
                saved.push_back({baseId, muted.originalVoiceId});
            }
        }
        if (saved.empty()) {
            return;
        }
        const auto count = static_cast<std::uint32_t>(saved.size());
        if (!argInterface.OpenRecord(RECORD_TYPE, RECORD_VERSION) || !argInterface.WriteRecordData(&count, sizeof(count)) ||
            !argInterface.WriteRecordData(saved.data(), static_cast<std::uint32_t>(saved.size() * sizeof(SavedBase)))) {
            spdlog::error("vanilla_voice_write_failed count={}", count);
            return;
        }
        spdlog::info("vanilla_voice_saved_muted count={}", count);
    }

    void VanillaVoiceMute::read(SKSE::SerializationInterface& argInterface, std::uint32_t argVersion, std::uint32_t argLength) {
        // FormIDs are resolved against the loaded save's plugin order. A base or voice whose plugin
        // is gone is skipped; restoreBase only changes a base that still has the silent voice.
        std::uint32_t count = 0;
        if (argVersion != RECORD_VERSION || argLength < sizeof(count) || argInterface.ReadRecordData(&count, sizeof(count)) != sizeof(count) ||
            argLength != sizeof(count) + count * sizeof(SavedBase)) {
            spdlog::warn("vanilla_voice_record_skipped version={} length={}", argVersion, argLength);
            return;
        }
        for (std::uint32_t index = 0; index < count; ++index) {
            SavedBase entry;
            if (argInterface.ReadRecordData(&entry, sizeof(entry)) != sizeof(entry)) {
                spdlog::error("vanilla_voice_read_failed index={}", index);
                return;
            }
            RE::FormID baseId = 0;
            RE::FormID voiceId = 0;
            if (!argInterface.ResolveFormID(entry.baseId, baseId)) {
                continue;
            }
            if (entry.originalVoiceId != 0 && !argInterface.ResolveFormID(entry.originalVoiceId, voiceId)) {
                continue;
            }
            restoreBase(baseId, voiceId);
        }
        spdlog::info("vanilla_voice_loaded_muted count={}", count);
    }

    RE::BGSVoiceType* VanillaVoiceMute::silentVoice() {
        // Looked up on first use, after the data files loaded. Missing CHIM.esp leaves voices alone.
        static RE::BGSVoiceType* voice = []() -> RE::BGSVoiceType* {
            auto* dataHandler = RE::TESDataHandler::GetSingleton();
            auto* found = dataHandler ? dataHandler->LookupForm<RE::BGSVoiceType>(SILENT_VOICE_LOCAL_ID, PLUGIN_FILE) : nullptr;
            if (!found) {
                spdlog::warn("vanilla_voice_mute_disabled reason=silent_voice_missing plugin={}", PLUGIN_FILE);
            }
            return found;
        }();
        return voice;
    }

    void VanillaVoiceMute::restoreBase(RE::FormID argBaseId, RE::FormID argVoiceId) {
        // The voice is only put back on a base that still has the silent one.
        auto* base = RE::TESForm::LookupByID<RE::TESNPC>(argBaseId);
        if (!base || !isSilentVoice(base->voiceType)) {
            return;
        }
        base->voiceType = argVoiceId ? RE::TESForm::LookupByID<RE::BGSVoiceType>(argVoiceId) : nullptr;
    }
}

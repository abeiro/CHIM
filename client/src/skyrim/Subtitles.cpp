// Subtitles. See Subtitles.h.

#include "skyrim/Subtitles.h"

#include "skyrim/PluginForms.h"

#include <vector>

namespace chim {
    namespace {
        // CHIM.esp's narration speaker, CHIM_NarrationSpeaker (plugin/build_speaker_records.py).
        constexpr RE::FormID NARRATION_SPEAKER_LOCAL_ID = 0x8B3;

        // The speaker placed for the line on screen. Game thread only. The handle is trusted only while it still
        // resolves to the same FormID with the speaker's base, so a reference of another loaded game is never touched.
        RE::ObjectRefHandle narrationSpeaker;
        RE::FormID          narrationSpeakerId = 0;

        RE::BGSTalkingActivator* narrationSpeakerBase() {
            auto* data = RE::TESDataHandler::GetSingleton();
            auto* form = data ? PluginForms::lookup(*data, NARRATION_SPEAKER_LOCAL_ID, "CHIM.esp") : nullptr;
            return form ? form->As<RE::BGSTalkingActivator>() : nullptr;
        }

        RE::TESObjectREFR* placedNarrationSpeaker(const RE::BGSTalkingActivator* argBase) {
            const auto reference = narrationSpeaker.get();
            if (!reference || reference->GetFormID() != narrationSpeakerId || reference->GetBaseObject() != argBase) {
                return nullptr;
            }
            return reference.get();
        }
    }

    bool Subtitles::show(RE::TESObjectREFR* argSpeaker, const std::string& argText) {
        // As in the old plugin: clear the current subtitles, then push one forced entry. The manager's
        // lock is held while its list changes, because the game reads it every frame.
        auto* manager = RE::SubtitleManager::GetSingleton();
        if (!manager || !argSpeaker || argText.empty()) {
            return false;
        }
        RE::SubtitleInfo subtitle;
        subtitle.speaker = argSpeaker->GetHandle();
        subtitle.pad04 = AI_SUBTITLE_MARK;
        subtitle.subtitle = argText.c_str();
        subtitle.targetDistance = 10.0f;
        subtitle.forceDisplay = true;

        manager->KillSubtitles();
        RE::BSSpinLockGuard lock(manager->lock);
        manager->subtitles.clear();
        manager->subtitles.push_back(subtitle);
        return true;
    }

    bool Subtitles::showNarration(const std::string& argName, const std::string& argText) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        auto* base = narrationSpeakerBase();
        if (!base || !player->GetParentCell()) {
            return show(player, argText);
        }
        auto* speaker = placedNarrationSpeaker(base);
        if (speaker) {
            speaker->MoveTo(player);
        } else {
            const auto placed = player->PlaceObjectAtMe(base, false);
            if (!placed) {
                spdlog::warn("narration_speaker_not_placed reason=place_failed");
                return show(player, argText);
            }
            speaker = placed.get();
            narrationSpeaker = speaker->GetHandle();
            narrationSpeakerId = speaker->GetFormID();
        }
        speaker->SetDisplayName(RE::BSFixedString(argName.empty() ? std::string(base->GetName()) : argName), true);
        return show(speaker, argText);
    }

    void Subtitles::clearNarration() {
        // The speaker is deleted after each line, so a save holds none unless it was made mid-line.
        auto* base = narrationSpeakerBase();
        auto* speaker = base ? placedNarrationSpeaker(base) : nullptr;
        narrationSpeaker = {};
        narrationSpeakerId = 0;
        if (!speaker) {
            return;
        }
        clear(speaker);
        speaker->Disable();
        speaker->SetDelete(true);
    }

    void Subtitles::clear(RE::TESObjectREFR* argSpeaker) {
        // Only entries carrying the AI mark for this speaker are dropped; the rest are kept in order.
        auto* manager = RE::SubtitleManager::GetSingleton();
        if (!manager || !argSpeaker) {
            return;
        }
        // When nothing else is left the HUD line is also killed, as show() does before a new line.
        const auto speaker = argSpeaker->GetHandle();
        bool       nothingLeft = false;
        {
            RE::BSSpinLockGuard          lock(manager->lock);
            std::vector<RE::SubtitleInfo> kept;
            for (const auto& subtitle : manager->subtitles) {
                if (subtitle.pad04 != AI_SUBTITLE_MARK || subtitle.speaker != speaker) {
                    kept.push_back(subtitle);
                }
            }
            if (kept.size() == manager->subtitles.size()) {
                return;
            }
            manager->subtitles.clear();
            for (const auto& subtitle : kept) {
                manager->subtitles.push_back(subtitle);
            }
            nothingLeft = kept.empty();
        }
        if (nothingLeft) {
            manager->KillSubtitles();
        }
    }
}

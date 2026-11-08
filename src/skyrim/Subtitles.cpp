// Subtitles. See Subtitles.h.

#include "skyrim/Subtitles.h"

#include <vector>

namespace chim {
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

// Subtitles. See Subtitles.h.

#include "skyrim/Subtitles.h"

namespace chim {
    void Subtitles::show(RE::TESObjectREFR* argSpeaker, const std::string& argText) {
        // As in the old plugin: clear the current subtitles, then push one forced entry. The manager's
        // lock is held while its list changes, because the game reads it every frame.
        auto* manager = RE::SubtitleManager::GetSingleton();
        if (!manager || !argSpeaker || argText.empty()) {
            return;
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
    }
}

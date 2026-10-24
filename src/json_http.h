// Internal helpers shared by the chim_transport sources only. The plugin and
// CLI targets do not include this header (they do not link httplib or JSON).

#pragma once

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <string>

namespace chim {
    // nlohmann parse with a nesting-depth bound (16); discarded on any failure. Defined in transport.cpp.
    nlohmann::json parseBoundedJson(const std::string& argText);

    // Bounded loopback API client: 2 s connect, 2 s per read/write, argMaxTimeout
    // in total, 16 KiB response, no keep-alive, no redirects. Defined in requests.cpp.
    httplib::Client makeApiClient(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout);

    // Serializes JSON; invalid UTF-8 from game strings becomes U+FFFD instead of throwing. Defined in requests.cpp.
    std::string dumpJson(const nlohmann::json& argValue);

    struct NpcPageView;
    // The NPC Details part of a master menu snapshot. Defined in features/npc/NpcDetails.cpp.
    nlohmann::json npcPageJson(const NpcPageView& argView);

    struct SettingsPageView;
    // The Settings part of a master menu snapshot. Defined in features/settings/PrismaSettings.cpp.
    nlohmann::json settingsPageJson(const SettingsPageView& argView);

    struct LearnedPageView;
    // Read-only learned display omits entry IDs and both revision tokens.
    nlohmann::json learnedPageJson(const LearnedPageView& argView);

    struct DiaryPageView;
    // Display-only diary snapshot; no cursor or entry ID is exposed to the page.
    nlohmann::json diaryPageJson(const DiaryPageView& argView);

    struct HistoryPageView;
    // The Conversation History part of a master menu snapshot. Defined in features/history/ConversationHistory.cpp.
    nlohmann::json historyPageJson(const HistoryPageView& argView);

    struct SpeechMeta;
    // Validates reply.speech: speech ID, the exact audio route for it, a 64
    // lowercase hex SHA-256, 46 B-16 MiB and content_type audio/wav. Ordered content requires explicit opt-in. Defined in voice.cpp.
    bool readSpeechMeta(const nlohmann::json& argSpeech, SpeechMeta& argOut, bool argOrderedSegments = false);
}

// Internal helpers shared by the chim_transport sources only. The plugin and
// CLI targets do not include this header (they do not link httplib or JSON).

#pragma once

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstddef>
#include <string>
#include <utility>

namespace chim {
    // nlohmann parse with a nesting-depth bound (16); discarded on any failure. Defined in transport.cpp.
    nlohmann::json parseBoundedJson(const std::string& argText);

    // An HTTP client for the API base that puts the base's path prefix (empty, or such as "/ChimServer")
    // in front of every request path, so call sites keep using the plain "/api/v1/..." routes. The
    // methods mirror the httplib::Client calls the call sites already make.
    class ApiClient {
    public:
        ApiClient(const std::string& argOrigin, std::string argPathPrefix) : memberClient(argOrigin), memberPathPrefix(std::move(argPathPrefix)) {}

        template <typename... Args>
        httplib::Result Get(const std::string& argPath, Args&&... argRest) {
            return memberClient.Get(memberPathPrefix + argPath, std::forward<Args>(argRest)...);
        }

        template <typename... Args>
        httplib::Result Post(const std::string& argPath, Args&&... argRest) {
            return memberClient.Post(memberPathPrefix + argPath, std::forward<Args>(argRest)...);
        }

        template <typename... Args>
        httplib::Result Patch(const std::string& argPath, Args&&... argRest) {
            return memberClient.Patch(memberPathPrefix + argPath, std::forward<Args>(argRest)...);
        }

        void set_payload_max_length(std::size_t argLength) {
            memberClient.set_payload_max_length(argLength);
        }

        // The underlying client, for the settings applied once in makeApiClient.
        httplib::Client& raw() {
            return memberClient;
        }

    private:
        httplib::Client memberClient;
        std::string     memberPathPrefix;
    };

    // Bounded API client: 2 s connect, 2 s per read/write, argMaxTimeout in total, 16 KiB response,
    // no keep-alive, no redirects. argApiBase is a validated "http://host[:port][/prefix]".
    // Defined in requests.cpp.
    ApiClient makeApiClient(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout);

    // Largest accepted body of GET /api/v1/dialogue/turns/{id}, GET .../speeches and every POST acknowledgement
    // that echoes the whole turn (dialogue request, turn snapshot, turn presentation and cancel). Every
    // free-text code point counts as 6 bytes (the server escapes U+2028/U+2029). With every bounded field at its maximum and every optional field present, the turn is at most 41,238 bytes:
    // eight 256-character names, 500-character player text, the 400-character reply as text and as segments,
    // a 256-character error message and a 16,530-byte notification (an 8 KiB relay error doubled by
    // re-encoding). Eight speech lines add 9,505 bytes (the reply again as line text and line segments, plus
    // IDs, hashes and receipts), so speeches is at most 50,792 bytes. The acknowledgement adds its own
    // notification and replaced IDs to the turn, at most 58,358 bytes. The snapshot and presentation
    // acknowledgements add two flags to the turn, and cancel adds its own notification and four small fields
    // without replaced IDs, so none is larger than the request acknowledgement. 64 KiB stays above them all.
    constexpr std::size_t MAX_TURN_RESPONSE_BYTES = 65536;

    // One bounded turn, speeches or request exchange. status is 0 when no complete response arrived (a
    // transport failure that may be retried). tooLarge marks a body that exceeded MAX_TURN_RESPONSE_BYTES (for
    // a GET, only with status 200): a definite refusal, never retried. The body is kept only for a complete response.
    struct TurnResponse {
        int            status = 0;
        std::string    body;
        bool           tooLarge = false;
        httplib::Error error = httplib::Error::Success;
    };

    // GETs one turn or speeches path with makeApiClient's waits and counts the body bytes itself, so an
    // oversized body is told apart from a lost connection whether or not the server sends Content-Length.
    // Defined in requests.cpp.
    TurnResponse getTurnResource(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout, const std::string& argPath);

    // POSTs one body whose acknowledgement echoes the whole turn, with makeApiClient's waits, and counts the
    // acknowledgement bytes the same way. A body above the limit is tooLarge whatever its status. Callers choose
    // this per route; every other POST keeps makeApiClient's general limit. Defined in requests.cpp.
    TurnResponse postTurnRequest(const std::string& argApiBase, std::chrono::milliseconds argMaxTimeout, const std::string& argPath,
        const std::string& argBody);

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

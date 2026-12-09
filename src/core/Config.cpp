// Reads chim.ini. A small line reader is used instead of the Windows profile API, so relative
// paths resolve against the game folder and no Windows header is needed here.

#include "core/Config.h"

#include "core/Log.h"

#include <spdlog/fmt/ranges.h>

#include <algorithm>
#include <cctype>
#include <fstream>

namespace chim {
    Config& Config::get() {
        // Function-local static: created on first use, before any worker thread exists.
        static Config instance;
        return instance;
    }

    void Config::load(const std::filesystem::path& argPath) {
        // Reads "key=value" lines; ";" and "#" start comments and "[name]" opens a section.
        std::ifstream file(argPath);
        if (!file) {
            spdlog::warn("config_default reason=file_not_found path={}", argPath.string());
            get().socketUrl = socketUrlFrom(get().apiUrl);
            return;
        }

        auto&       config = get();
        std::string section;
        std::string line;
        while (std::getline(file, line)) {
            line = trim(line);
            if (line.empty() || line.front() == ';' || line.front() == '#') {
                continue;
            }
            if (line.front() == '[' && line.back() == ']') {
                section = lower(trim(line.substr(1, line.size() - 2)));
                continue;
            }
            const auto separator = line.find('=');
            if (separator == std::string::npos) {
                continue;
            }
            const auto key = lower(trim(line.substr(0, separator)));
            const auto value = trim(line.substr(separator + 1));
            if (section == "log" && key == "level") {
                const auto level = lower(value);
                if (spdlog::level::from_str(level) != spdlog::level::off || level == "off") {
                    config.logLevel = level;
                } else {
                    spdlog::warn("config_ignored key=log.level value={}", value);
                }
            } else if (section == "connection" && key == "apiurl") {
                config.apiUrl = value;
            } else if (section == "connection" && key == "socketurl") {
                config.socketUrl = value;
            } else if (section == "npcs" && key == "actorkeywords") {
                config.npcKeywords = list(value);
            } else if (section == "npcs" && key == "races") {
                config.npcRaces = list(value);
            } else if (section == "npcs" && key == "adddistance") {
                number(key, value, 0.0f, 100000.0f, config.npcAddDistance);
            } else if (section == "npcs" && key == "namesettleseconds") {
                number(key, value, 0.0f, 300.0f, config.npcNameSettleSeconds);
            } else if (section == "context" && key == "listendistance") {
                number(key, value, 1.0f, 100000.0f, config.listenDistance);
            } else if (section == "context" && key == "nearbydistance") {
                number(key, value, 1.0f, 100000.0f, config.nearbyDistance);
            } else if (section == "context" && key == "locationsettleseconds") {
                number(key, value, 0.0f, 120.0f, config.locationSettleSeconds);
            } else if (section == "context" && key == "vanilladialogue") {
                config.vanillaDialogue = flag(value);
            } else if (section == "dialogue" && key == "rechatmode") {
                const auto mode = lower(value);
                if (mode == "off" || mode == "tight" || mode == "conversational" || mode == "group" || mode == "random") {
                    config.rechatMode = mode;
                }
            } else if (section == "dialogue" && key == "rechatmaxturns") {
                number(key, value, 0.0f, 1000.0f, config.rechatMaxTurns);
            } else if (section == "dialogue" && key == "rechatoffwhilesneaking") {
                config.rechatOffWhileSneaking = flag(value);
            } else if (section == "dialogue" && key == "cancelonplayercombat") {
                config.cancelOnPlayerCombat = flag(value);
            } else if (section == "dialogue" && key == "playermood") {
                config.playerMood = lower(value);
            } else if (section == "audio" && key == "volume") {
                number(key, value, 0.0f, 500.0f, config.audio.volume);
            } else if (section == "audio" && key == "headvoicevolume") {
                number(key, value, 0.0f, 500.0f, config.audio.headVoiceVolume);
            } else if (section == "audio" && key == "spatial") {
                config.audio.spatial = flag(value);
            } else if (section == "audio" && key == "cameraheading") {
                config.audio.cameraHeading = flag(value);
            } else if (section == "audio" && key == "invertheading") {
                config.audio.invertHeading = flag(value);
            } else if (section == "audio" && key == "distancescaler") {
                number(key, value, 0.0f, 100.0f, config.audio.distanceScaler);
            } else if (section == "audio" && key == "pausewithmenus") {
                config.audio.pauseWithMenus = flag(value);
            } else if (section == "audio" && key == "preclip") {
                number(key, value, 0.0f, 2.0f, config.audio.preClip);
            } else if (section == "audio" && key == "postclip") {
                number(key, value, 0.0f, 2.0f, config.audio.postClip);
            } else if (section == "audio" && key == "vanillavoicerestoreseconds") {
                number(key, value, 0.0f, 120.0f, config.audio.vanillaVoiceRestoreSeconds);
            } else if (section == "audio" && key == "headtrackingreleaseseconds") {
                number(key, value, 0.0f, 120.0f, config.audio.headTrackingReleaseSeconds);
            } else if (section == "audio" && key == "mouthbusywaitseconds") {
                number(key, value, 0.0f, 120.0f, config.audio.mouthBusyWaitSeconds);
            } else if (section == "npcs" && key == "activatekey") {
                number(key, value, 0.0f, 255.0f, config.npcActivateKey);
            } else if (section == "npcs" && key == "resetkey") {
                number(key, value, 0.0f, 255.0f, config.npcResetKey);
            } else if (section == "chat" && key == "togglekey") {
                number(key, value, 0.0f, 255.0f, config.chatToggleKey);
            } else if (section == "chat" && key == "showrecentcontext") {
                config.chatShowRecentContext = flag(value);
            } else if (section == "chat" && key == "contextkey") {
                number(key, value, 0.0f, 255.0f, config.chatContextKey);
            } else if (section == "menu" && key == "togglekey") {
                number(key, value, 0.0f, 255.0f, config.menuToggleKey);
            } else if (section == "utilities" && key == "togglekey") {
                number(key, value, 0.0f, 255.0f, config.utilitiesToggleKey);
            } else if (section == "utilities" && key == "autosynclocations") {
                config.utilitiesAutoSyncLocations = flag(value);
            } else if (section == "soulgaze" && key == "key") {
                number(key, value, 0.0f, 255.0f, config.soulgazeKey);
            } else if (section == "soulgaze" && key == "gestures") {
                config.soulgazeGestures = flag(value);
            } else if (section == "perception" && key == "enabled") {
                config.perceptionEnabled = flag(value);
            } else if (section == "perception" && key == "fovdegrees") {
                number(key, value, 30.0f, 170.0f, config.perceptionFovDegrees);
            } else if (section == "perception" && key == "interiorrange") {
                number(key, value, 256.0f, 8192.0f, config.perceptionInteriorRange);
            } else if (section == "perception" && key == "exteriorrange") {
                number(key, value, 256.0f, 8192.0f, config.perceptionExteriorRange);
            } else if (section == "interact" && key == "key") {
                number(key, value, 0.0f, 255.0f, config.interactKey);
            } else if (section == "vision" && key == "background") {
                config.visionBackground = flag(value);
            } else if (section == "vision" && key == "usesoulgaze") {
                config.visionUseSoulGaze = flag(value);
            } else if (section == "voice" && key == "pushtotalkkey") {
                number(key, value, 0.0f, 255.0f, config.voice.pushToTalkKey);
            } else if (section == "voice" && key == "maxseconds") {
                number(key, value, 1.0f, MAX_VOICE_SECONDS, config.voice.maxSeconds);
            } else if (section == "voice" && key == "openmickey") {
                number(key, value, 0.0f, 255.0f, config.voice.openMicKey);
            } else if (section == "voice" && key == "microphonedeviceid") {
                config.voice.microphoneDeviceId = value;
            } else if (section == "seat" && key == "searchradius") {
                number(key, value, 100.0f, 8192.0f, config.seat.searchRadius);
            } else if (section == "seat" && key == "maxheightdifference") {
                number(key, value, 0.0f, 4096.0f, config.seat.maxHeightDifference);
            } else if (section == "seat" && key == "durationgamehours") {
                number(key, value, 0.1f, 72.0f, config.seat.durationGameHours);
            } else if (section == "seat" && key == "leavedistance") {
                number(key, value, 500.0f, 100000.0f, config.seat.leaveDistance);
            } else if (section == "seat" && key == "maxattempts") {
                number(key, value, 1.0f, 10.0f, config.seat.maxAttempts);
            } else if (section == "seat" && key == "noprogressseconds") {
                number(key, value, 1.0f, 60.0f, config.seat.noProgressSeconds);
            } else if (section == "seat" && key == "maxwalkseconds") {
                number(key, value, 5.0f, 300.0f, config.seat.maxWalkSeconds);
            } else if (section == "seat" && key == "groundfallback") {
                config.seat.groundFallback = flag(value);
            } else if (section == "seat" && key == "respectownership") {
                config.seat.respectOwnership = flag(value);
            } else if (section == "seat" && key == "excludekeywords") {
                config.seat.excludeKeywords = list(value);
            } else if (section == "quests" && key == "vanilladialoguerunmethod") {
                const auto method = lower(value);
                if (method == "fragment" || method == "say") {
                    config.quests.vanillaDialogueRunMethod = method;
                } else {
                    spdlog::warn("config_ignored key=quests.vanilladialoguerunmethod value={}", value);
                }
            } else if (section == "quests" && key == "vanilladialoguemaxdistance") {
                number(key, value, 64.0f, 100000.0f, config.quests.vanillaDialogueMaxDistance);
            } else if (section == "questmilestones" && key == "readjournalentry") {
                config.questMilestones.readJournalEntry = flag(value);
            } else if (section == "lipsync" && key == "resolution") {
                number(key, value, 100.0f, 100000.0f, config.lipSync.resolutionMicroseconds);
            } else if (section == "lipsync" && key == "intensity") {
                number(key, value, 0.0f, 5.0f, config.lipSync.intensity);
            } else if (section == "lipsync" && key == "betterfacialanimations") {
                config.lipSync.betterFacialAnimations = flag(value);
            }
        }
        if (config.socketUrl.empty()) {
            config.socketUrl = socketUrlFrom(config.apiUrl);
        }
        // The log level applies from here on; lines at that level are flushed too, so a crash keeps them.
        if (auto logger = spdlog::default_logger()) {
            const auto level = spdlog::level::from_str(config.logLevel);
            logger->set_level(level);
            logger->flush_on(std::min(level, spdlog::level::info));
            spdlog::info("config_log level={}", config.logLevel);
        }
        // One key cannot both open the chat or the Utilities window (or activate or reset an NPC) and record speech; push-to-talk gives way.
        const auto talkKey = config.voice.pushToTalkKey;
        if (talkKey != 0.0f && (talkKey == config.chatToggleKey || talkKey == config.utilitiesToggleKey || talkKey == config.npcActivateKey ||
                                   talkKey == config.npcResetKey)) {
            spdlog::error("config_ignored key=pushtotalkkey value={} reason=same_as_chat_utilities_or_activate_key", talkKey);
            config.voice.pushToTalkKey = 0.0f;
        }
        // The reset key gives way to the chat, Utilities and activate keys, which came first.
        const auto resetKey = config.npcResetKey;
        if (resetKey != 0.0f && (resetKey == config.chatToggleKey || resetKey == config.utilitiesToggleKey || resetKey == config.npcActivateKey)) {
            spdlog::warn("config_ignored key=npcs.resetkey value={} reason=key_conflict", resetKey);
            config.npcResetKey = 0.0f;
        }
        const auto visionKey = static_cast<std::uint32_t>(config.soulgazeKey);
        if (visionKey != 0 && (visionKey == static_cast<std::uint32_t>(config.chatToggleKey) ||
                visionKey == static_cast<std::uint32_t>(config.utilitiesToggleKey) ||
                visionKey == static_cast<std::uint32_t>(config.npcActivateKey) ||
                visionKey == static_cast<std::uint32_t>(config.npcResetKey) ||
                visionKey == static_cast<std::uint32_t>(config.voice.pushToTalkKey))) {
            spdlog::warn("config_ignored key=soulgaze.key reason=key_conflict");
            config.soulgazeKey = 0.0f;
        }
        // The menu and Recent Context keys came last, so they give way to every
        // earlier key, and the Recent Context key also to the menu key.
        const auto takenBefore = [&config](std::uint32_t argKey) {
            return argKey == static_cast<std::uint32_t>(config.chatToggleKey) || argKey == static_cast<std::uint32_t>(config.utilitiesToggleKey) ||
                argKey == static_cast<std::uint32_t>(config.npcActivateKey) || argKey == static_cast<std::uint32_t>(config.npcResetKey) ||
                argKey == static_cast<std::uint32_t>(config.voice.pushToTalkKey) ||
                argKey == static_cast<std::uint32_t>(config.soulgazeKey);
        };
        const auto menuKey = static_cast<std::uint32_t>(config.menuToggleKey);
        if (menuKey != 0 && takenBefore(menuKey)) {
            spdlog::warn("config_ignored key=menu.togglekey value={} reason=key_conflict", menuKey);
            config.menuToggleKey = 0.0f;
        }
        const auto contextKey = static_cast<std::uint32_t>(config.chatContextKey);
        if (contextKey != 0 && (takenBefore(contextKey) || contextKey == static_cast<std::uint32_t>(config.menuToggleKey))) {
            spdlog::warn("config_ignored key=chat.contextkey value={} reason=key_conflict", contextKey);
            config.chatContextKey = 0.0f;
        }
        // The open mic key came last of all, so it gives way to every other key.
        const auto openMicKey = static_cast<std::uint32_t>(config.voice.openMicKey);
        if (openMicKey != 0 && (takenBefore(openMicKey) || openMicKey == static_cast<std::uint32_t>(config.menuToggleKey) ||
                                   openMicKey == static_cast<std::uint32_t>(config.chatContextKey))) {
            spdlog::warn("config_ignored key=voice.openmickey value={} reason=key_conflict", openMicKey);
            config.voice.openMicKey = 0.0f;
        }
        // The Interact key came last of all, after the open mic key, so it gives way to every other key.
        const auto interactKey = static_cast<std::uint32_t>(config.interactKey);
        if (interactKey != 0 && (takenBefore(interactKey) || interactKey == static_cast<std::uint32_t>(config.menuToggleKey) ||
                                    interactKey == static_cast<std::uint32_t>(config.chatContextKey) ||
                                    interactKey == static_cast<std::uint32_t>(config.voice.openMicKey))) {
            spdlog::warn("config_ignored key=interact.key value={} reason=key_conflict", interactKey);
            config.interactKey = 0.0f;
        }
        spdlog::info("config_loaded path={} api_transport={} socket_transport={} npc_keywords={} npc_races={} npc_add_distance={} npc_name_settle_seconds={} "
                     "listen_distance={} nearby_distance={} location_settle_seconds={}",
            argPath.string(), Log::transport(config.apiUrl), Log::transport(config.socketUrl), fmt::join(config.npcKeywords, ","),
            fmt::join(config.npcRaces, ","), config.npcAddDistance,
            config.npcNameSettleSeconds, config.listenDistance, config.nearbyDistance, config.locationSettleSeconds);
        spdlog::info("config_audio volume={} head_voice_volume={} spatial={} camera_heading={} invert_heading={} distance_scaler={} pause_with_menus={} "
                     "pre_clip={} post_clip={} vanilla_voice_restore_seconds={} head_tracking_release_seconds={} mouth_busy_wait_seconds={} "
                     "lip_resolution_us={} lip_intensity={}",
            config.audio.volume, config.audio.headVoiceVolume, config.audio.spatial, config.audio.cameraHeading, config.audio.invertHeading,
            config.audio.distanceScaler, config.audio.pauseWithMenus, config.audio.preClip, config.audio.postClip,
            config.audio.vanillaVoiceRestoreSeconds, config.audio.headTrackingReleaseSeconds, config.audio.mouthBusyWaitSeconds, config.lipSync.resolutionMicroseconds, config.lipSync.intensity);
        spdlog::info("config_voice push_to_talk_key={} max_seconds={} microphone={} open_mic_key={}", config.voice.pushToTalkKey, config.voice.maxSeconds,
            config.voice.microphoneDeviceId.empty() ? "default" : "configured", config.voice.openMicKey);
        spdlog::info("config_vision background={} use_soulgaze={} soulgaze_key={} soulgaze_gestures={}", config.visionBackground,
            config.visionUseSoulGaze, config.soulgazeKey, config.soulgazeGestures);
        spdlog::info("config_dialogue rechat_mode={} rechat_max_turns={} rechat_off_while_sneaking={} cancel_on_player_combat={} player_mood={}",
            config.rechatMode, static_cast<unsigned>(config.rechatMaxTurns), config.rechatOffWhileSneaking, config.cancelOnPlayerCombat,
            config.playerMood);
        spdlog::info("config_quests run_method={} max_distance={}", config.quests.vanillaDialogueRunMethod, config.quests.vanillaDialogueMaxDistance);
        spdlog::info("config_quest_milestones read_journal_entry={}", config.questMilestones.readJournalEntry);
    }

    void Config::number(const std::string& argKey, const std::string& argValue, float argMin, float argMax, float& argTarget) {
        // A value that is not a number, or is outside [argMin, argMax], keeps the default and is logged.
        try {
            const auto parsed = std::stof(argValue);
            if (parsed >= argMin && parsed <= argMax) {
                argTarget = parsed;
                return;
            }
        } catch (const std::exception&) {
        }
        spdlog::warn("config_ignored key={} value={} allowed={}..{}", argKey, argValue, argMin, argMax);
    }

    std::string Config::socketUrlFrom(std::string argApiUrl) {
        // Trailing slashes and an /api/v1 suffix are dropped before /ws is added.
        while (!argApiUrl.empty() && argApiUrl.back() == '/') {
            argApiUrl.pop_back();
        }
        constexpr std::string_view apiSuffix = "/api/v1";
        if (argApiUrl.ends_with(apiSuffix)) {
            argApiUrl.resize(argApiUrl.size() - apiSuffix.size());
        }
        return argApiUrl + "/ws";
    }

    bool Config::flag(const std::string& argValue) {
        // 1, true, yes and on (any case) are true; everything else is false.
        const auto text = lower(argValue);
        return text == "1" || text == "true" || text == "yes" || text == "on";
    }

    std::string Config::trim(const std::string& argText) {
        // Only ASCII whitespace is trimmed; the file is expected to be plain ASCII or UTF-8.
        const auto first = argText.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) {
            return {};
        }
        const auto last = argText.find_last_not_of(" \t\r\n");
        return argText.substr(first, last - first + 1);
    }

    std::vector<std::string> Config::list(const std::string& argText) {
        // Splits on commas, trims each item and drops empty ones, so "a, b,," gives {"a", "b"}.
        std::vector<std::string> items;
        std::size_t              start = 0;
        while (start <= argText.size()) {
            const auto end = (std::min)(argText.find(',', start), argText.size());
            if (auto item = trim(argText.substr(start, end - start)); !item.empty()) {
                items.push_back(std::move(item));
            }
            start = end + 1;
        }
        return items;
    }

    std::string Config::lower(std::string argText) {
        // unsigned char cast avoids undefined behaviour for bytes above 127.
        std::transform(argText.begin(), argText.end(), argText.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
        return argText;
    }
}

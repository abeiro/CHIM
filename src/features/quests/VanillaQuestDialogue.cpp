// Vanilla quest progression from CHIM dialogue: lists the offered quest lines after a played reply,
// asks the server which one the exchange meant, and runs it only under every guard. See the header.

#include "features/quests/VanillaQuestDialogue.h"

#include "core/Config.h"
#include "core/LoadEpoch.h"
#include "core/Log.h"
#include "features/references/ReferenceResolver.h"
#include "net/ApiClient.h"
#include "skyrim/GameTask.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <thread>

namespace chim {
    namespace {
        // How long a run waits for its quest's stage event before it is logged as unconfirmed.
        constexpr auto CONFIRM_WAIT = std::chrono::seconds(2);
        // Action IDs remembered per game, so a repeated answer never runs a line twice.
        constexpr std::size_t MAX_APPLIED_ACTIONS = 64;

        // True when argText can be sent as an editor ID: 1 to 128 letters, digits, "_", "." or "-".
        bool validEditorId(const char* argText) {
            if (!argText) {
                return false;
            }
            const std::string_view text(argText);
            return !text.empty() && text.size() <= 128 &&
                std::ranges::all_of(text, [](unsigned char argChar) { return std::isalnum(argChar) || argChar == '_' || argChar == '.' || argChar == '-'; });
        }

        // A form as the server names it: the plugin that first defines it and its local FormID.
        std::optional<nlohmann::json> formKey(const RE::TESForm* argForm) {
            const auto* file = argForm ? argForm->GetFile(0) : nullptr;
            if (!file || argForm->IsDynamicForm()) {
                return std::nullopt;
            }
            return nlohmann::json{{"plugin", std::string(file->GetFilename())}, {"form_id", fmt::format("{:06X}", argForm->GetLocalFormID())}};
        }

        // A quest as the server names it: its form key and editor ID.
        std::optional<nlohmann::json> questKey(const RE::TESQuest* argQuest) {
            auto key = formKey(argQuest);
            const char* editorId = argQuest ? argQuest->GetFormEditorID() : nullptr;
            if (!key || !validEditorId(editorId)) {
                return std::nullopt;
            }
            (*key)["editor_id"] = editorId;
            return key;
        }

        // The quest type as the server's contract names it.
        const char* questType(const RE::TESQuest* argQuest) {
            switch (argQuest->GetType()) {
                case RE::QUEST_DATA::Type::kMainQuest:
                    return "main";
                case RE::QUEST_DATA::Type::kMagesGuild:
                    return "mages_guild";
                case RE::QUEST_DATA::Type::kThievesGuild:
                    return "thieves_guild";
                case RE::QUEST_DATA::Type::kDarkBrotherhood:
                    return "dark_brotherhood";
                case RE::QUEST_DATA::Type::kCompanionsQuest:
                    return "companions";
                case RE::QUEST_DATA::Type::kMiscellaneous:
                    return "misc";
                case RE::QUEST_DATA::Type::kDaedric:
                    return "daedric";
                case RE::QUEST_DATA::Type::kSideQuest:
                    return "side";
                case RE::QUEST_DATA::Type::kCivilWar:
                    return "civil_war";
                case RE::QUEST_DATA::Type::kDLC01_Vampire:
                    return "dawnguard";
                case RE::QUEST_DATA::Type::kDLC02_Dragonborn:
                    return "dragonborn";
                default:
                    return "none";
            }
        }

        // The fragment state as the server's contract names it.
        const char* fragmentName(QuestDialogue::FragmentState argState) {
            switch (argState) {
                case QuestDialogue::FragmentState::RESOLVED:
                    return "resolved";
                case QuestDialogue::FragmentState::MISSING_FUNCTION:
                    return "missing_function";
                case QuestDialogue::FragmentState::UNRESOLVED:
                    return "unresolved";
                default:
                    return "none";
            }
        }

        // A display name the server accepts (1 to 128 characters, one line), or empty.
        std::string displayName(const char* argName) {
            std::string name = argName ? argName : "";
            if (name.empty() || name.size() > 128 * 4 ||
                std::ranges::any_of(name, [](unsigned char argChar) { return argChar < 32 || argChar == 127; })) {
                return {};
            }
            return name;
        }

        // A prompt's words in lowercase, without punctuation, joined by single spaces, so two lines the
        // player cannot tell apart compare equal.
        std::string normalizedWords(const std::string& argText) {
            std::string words;
            bool        space = false;
            for (const unsigned char letter : argText) {
                if (std::isalnum(letter) || letter >= 0x80) {
                    if (space && !words.empty()) {
                        words.push_back(' ');
                    }
                    words.push_back(static_cast<char>(std::tolower(letter)));
                    space = false;
                } else {
                    space = true;
                }
            }
            return words;
        }

        // Reads a six-hex-digit local FormID; 0 when it is not one.
        RE::FormID localFormId(const std::string& argText) {
            RE::FormID value = 0;
            const auto result = std::from_chars(argText.data(), argText.data() + argText.size(), value, 16);
            return result.ec == std::errc() && result.ptr == argText.data() + argText.size() ? value : 0;
        }

        // Text of a JSON string field, or empty.
        std::string text(const nlohmann::json& argObject, const char* argKey) {
            const auto field = argObject.find(argKey);
            return field != argObject.end() && field->is_string() ? field->get<std::string>() : std::string();
        }
    }

    VanillaQuestDialogue& VanillaQuestDialogue::get() {
        // One instance for the process.
        static VanillaQuestDialogue instance;
        return instance;
    }

    bool VanillaQuestDialogue::enabled() {
        // Not read, or read as off: nothing is listed or sent.
        return get().enabledMirror.state.load() == 1;
    }

    void VanillaQuestDialogue::refreshSettings(const char* argReason) {
        // Two ordered GETs through the existing settings read; they are not tied to a load, so a load in
        // between does not withdraw them. A failed read leaves the switch unknown (off for enabled).
        for (const bool shadow : {false, true}) {
            const std::string path = std::string("/api/v1/edit/config/") + (shadow ? SHADOW_KEY : ENABLED_KEY);
            const bool queued = ApiClient::get().get(path, [shadow, argReason](const ApiResponse& argResponse) {
                if (!argResponse.withdrawn) {
                    get().storeSetting(shadow, argResponse, argReason);
                }
            });
            if (!queued) {
                spdlog::debug("vanilla_quest_settings_not_read reason={} key={}", argReason, shadow ? SHADOW_KEY : ENABLED_KEY);
            }
        }
    }

    void VanillaQuestDialogue::storeSetting(bool argShadow, const ApiResponse& argResponse, const char* argReason) {
        // The answer must name the key and hold a boolean; its source says whether the server stores it.
        auto&       mirror = argShadow ? shadowMirror : enabledMirror;
        const char* key = argShadow ? SHADOW_KEY : ENABLED_KEY;
        const auto  item = argResponse.status == 200 && argResponse.body.is_object() ? argResponse.body.value("item", nlohmann::json::object())
                                                                                       : nlohmann::json::object();
        const auto  value = item.find("value");
        if (text(item, "key") != key || value == item.end() || !value->is_boolean()) {
            mirror.state = -1;
            spdlog::warn("vanilla_quest_setting_unknown reason={} key={} http_status={}", argReason, key, argResponse.status);
            return;
        }
        const int before = mirror.state.exchange(value->get<bool>() ? 1 : 0);
        mirror.stored = text(item, "source") == "global";
        if (before != mirror.state.load()) {
            spdlog::info("vanilla_quest_setting reason={} key={} value={} stored={}", argReason, key, value->get<bool>(), mirror.stored.load());
        }
    }

    int VanillaQuestDialogue::settingState(bool argShadow) const {
        return (argShadow ? shadowMirror : enabledMirror).state.load();
    }

    bool VanillaQuestDialogue::requestSetting(bool argShadow, bool argValue) {
        // The server stores the value only while the one last read is still stored, as the CHIM menu's
        // other setting saves do. The answer, or a fresh read on failure, updates the mirror.
        auto&      mirror = argShadow ? shadowMirror : enabledMirror;
        const int  current = mirror.state.load();
        const bool stored = mirror.stored.load();
        if (current < 0) {
            return false;
        }
        const char*    key = argShadow ? SHADOW_KEY : ENABLED_KEY;
        nlohmann::json expectedValue = nullptr;
        if (stored) {
            expectedValue = current == 1;
        }
        nlohmann::json body = {{"present", true}, {"value", argValue}, {"expected", {{"present", stored}, {"value", std::move(expectedValue)}}}};
        const bool     queued = ApiClient::get().patch(std::string("/api/v1/edit/config/") + key, std::move(body),
                [argShadow](const ApiResponse& argResponse) {
                    if (argResponse.withdrawn) {
                        return;
                    }
                    if (argResponse.status == 200) {
                        get().storeSetting(argShadow, argResponse, "mcm_saved");
                    } else {
                        spdlog::warn("vanilla_quest_setting_refused key={} http_status={} {}", argShadow ? SHADOW_KEY : ENABLED_KEY, argResponse.status,
                            Log::answer(argResponse.body));
                        get().refreshSettings("mcm_refused");
                    }
                },
                0, {});
        spdlog::info("vanilla_quest_setting_requested key={} value={} queued={}", key, argValue, queued);
        return queued;
    }

    void VanillaQuestDialogue::onReplyPlayed(std::int64_t argMessageId, RE::FormID argSpeakerId, std::uint64_t argOriginEpoch,
        const std::string& argSessionId) {
        // The played report was queued as a game task just before this one, so this request reaches the
        // server's ordered queue after it, and the server finds the reply already played.
        if (!enabled() || argMessageId < 1 || argSpeakerId == 0) {
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return;
        }
        const auto currentGeneration = generation.load();
        GameTask::add(tasks, [argMessageId, argSpeakerId, argOriginEpoch, argSessionId, currentGeneration]() {
            get().sendDecision(argMessageId, argSpeakerId, argOriginEpoch, argSessionId, currentGeneration);
        });
    }

    void VanillaQuestDialogue::invalidate(const char* argReason) {
        // Only a counter: a decision captured under an older value is refused when it would run.
        if (!enabled()) {
            return;
        }
        ++generation;
        spdlog::debug("vanilla_quest_invalidated reason={}", argReason);
    }

    void VanillaQuestDialogue::onTopicInfoEnded(RE::FormID argSpeakerId, RE::FormID argInfoId) {
        // Linked topics are tracked as the dialogue menu tracks them.
        if (enabled()) {
            QuestDialogue::get().noteLineEnded(argSpeakerId, argInfoId);
        }
    }

    void VanillaQuestDialogue::sendDecision(std::int64_t argMessageId, RE::FormID argSpeakerId, std::uint64_t argOriginEpoch,
        const std::string& argSessionId, std::uint64_t argGeneration) {
        // Lists the speaker's offered quest lines and posts them. Nothing is sent when no line has a
        // fragment, since nothing could then change a quest.
        const auto session = LoadEpoch::sessionOf(argOriginEpoch);
        if (!session || session->sessionId != argSessionId || generation.load() != argGeneration) {
            return;
        }
        auto* speaker = RE::TESForm::LookupByID<RE::Actor>(argSpeakerId);
        if (!speaker || !speaker->Is3DLoaded()) {
            return;
        }
        // The index costs one pass over every topic, so it is built the first time the feature is used.
        if (!indexBuilt) {
            QuestDialogue::get().buildIndex();
            indexBuilt = true;
        }
        // The listing runs on the game thread; its cost is logged so it can be watched in play.
        std::size_t dropped = 0;
        const auto  listed = std::chrono::steady_clock::now();
        const auto  options = QuestDialogue::get().list(speaker, dropped);
        const auto  listUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - listed).count();
        const bool  actionable = std::ranges::any_of(options, [](const QuestDialogue::Option& argOption) {
            return argOption.fragment == QuestDialogue::FragmentState::RESOLVED;
        });
        if (!actionable) {
            spdlog::debug("vanilla_quest_not_sent message_id={} speaker={:08X} options={} dropped={} list_us={} reason=no_fragment", argMessageId,
                argSpeakerId, options.size(), dropped, listUs);
            return;
        }
        auto speakerKey = formKey(speaker);
        if (!speakerKey && speaker->GetActorBase()) {
            speakerKey = formKey(speaker->GetActorBase());
        }
        const auto name = displayName(speaker->GetDisplayFullName());
        if (!speakerKey || name.empty()) {
            spdlog::info("vanilla_quest_not_sent message_id={} speaker={:08X} reason=speaker_unnamed", argMessageId, argSpeakerId);
            return;
        }
        // The runtime ID the reply was recorded under: the server checks it is the NPC that spoke it.
        (*speakerKey)["rid"] = ReferenceResolver::toRid(argSpeakerId);
        (*speakerKey)["name"] = name;

        Sent sent{argMessageId, argSpeakerId, argOriginEpoch, argSessionId, argGeneration, {}};
        auto list = nlohmann::json::array();
        for (const auto& option : options) {
            auto entry = optionJson(option);
            if (!entry) {
                ++dropped;
                continue;
            }
            list.push_back(std::move(*entry));
            sent.options.push_back({option.info->GetFormID(), option.quest->GetFormID(), normalizedWords(option.prompt)});
        }
        if (list.empty()) {
            return;
        }
        nlohmann::json body = {{"type", "vanilla_quest.decide"}, {"version", 1}, {"playthrough_id", session->playthroughId},
            {"session_id", argSessionId}, {"message_id", argMessageId}, {"speaker", std::move(*speakerKey)}, {"options", std::move(list)}};
        spdlog::info("vanilla_quest_decision_sent message_id={} speaker={:08X} options={} dropped={} list_us={}", argMessageId, argSpeakerId,
            sent.options.size(), dropped, listUs);
        ApiClient::get().post(DECIDE_PATH, std::move(body), [sent](const ApiResponse& argResponse) {
            if (!argResponse.withdrawn) {
                get().onAnswer(sent, argResponse.status, argResponse.body);
            }
        }, argOriginEpoch);
    }

    std::optional<nlohmann::json> VanillaQuestDialogue::optionJson(const QuestDialogue::Option& argOption) {
        // Every form must have a stable name; a quest whose stage a fragment sets must be nameable too,
        // so the server can apply its cross-quest rules.
        auto info = formKey(argOption.info);
        auto topic = formKey(argOption.topic);
        auto quest = questKey(argOption.quest);
        if (!info || !topic || !quest) {
            return std::nullopt;
        }
        (*quest)["name"] = displayName(argOption.quest->GetFullName());
        (*quest)["type"] = questType(argOption.quest);
        (*quest)["stage"] = argOption.quest->GetCurrentStageID();
        auto stageSets = nlohmann::json::array();
        for (const auto& set : argOption.stageSets) {
            auto target = questKey(set.quest);
            if (!target) {
                return std::nullopt;
            }
            nlohmann::json stage = nullptr;
            if (set.stage) {
                stage = *set.stage;
            }
            stageSets.push_back({{"quest", std::move(*target)}, {"stage", std::move(stage)}, {"when", set.end ? "end" : "begin"}});
        }
        return nlohmann::json{{"info", std::move(*info)}, {"topic", std::move(*topic)}, {"quest", std::move(*quest)}, {"prompt", argOption.prompt},
            {"speech_check", argOption.speechCheck}, {"fragment", fragmentName(argOption.fragment)}, {"sets_stages", std::move(stageSets)}};
    }

    void VanillaQuestDialogue::onAnswer(const Sent& argSent, int argStatus, const nlohmann::json& argBody) {
        // Every answer is logged. Only a live "run" goes further, and only while the plugin's own shadow
        // switch is off and nothing newer came first.
        if (argStatus != 200 || !argBody.is_object()) {
            spdlog::warn("vanilla_quest_decision_failed message_id={} http_status={} {}", argSent.messageId, argStatus, Log::answer(argBody));
            return;
        }
        const auto outcome = text(argBody, "outcome");
        // The server is the switch: an "off" answer means it was turned off since the last read.
        if (outcome == "off" && enabledMirror.state.exchange(0) != 0) {
            spdlog::info("vanilla_quest_setting reason=decision_answer key={} value=false", ENABLED_KEY);
        }
        spdlog::info("vanilla_quest_decision message_id={} outcome={} mode={} reason={} replayed={}", argSent.messageId, outcome,
            text(argBody, "mode"), text(argBody, "reason"), argBody.value("replayed", false));
        for (const char* key : {"would_run", "run"}) {
            const auto chosen = argBody.find(key);
            if (chosen != argBody.end() && chosen->is_object()) {
                const auto info = chosen->value("info", nlohmann::json::object());
                const auto quest = chosen->value("quest", nlohmann::json::object());
                spdlog::info("vanilla_quest_choice message_id={} kind={} info={}:{} quest={} expected_stage={}", argSent.messageId, key,
                    text(info, "plugin"), text(info, "form_id"), text(quest, "editor_id"), chosen->value("expected_stage", -1));
            }
        }
        if (outcome != "run") {
            return;
        }
        // A second guard: the mirrored shadow switch must have been read as off too.
        if (shadowMirror.state.load() != 0) {
            spdlog::info("vanilla_quest_run_skipped message_id={} reason=shadow_not_off", argSent.messageId);
            refreshSettings("run_answer");
            return;
        }
        if (generation.load() != argSent.generation) {
            spdlog::info("vanilla_quest_run_refused message_id={} reason=superseded", argSent.messageId);
            return;
        }
        const auto* tasks = SKSE::GetTaskInterface();
        const auto  run = argBody.find("run");
        if (!tasks || run == argBody.end() || !run->is_object()) {
            return;
        }
        GameTask::add(tasks, [argSent, runCopy = *run]() { get().apply(argSent, runCopy); });
    }

    void VanillaQuestDialogue::apply(const Sent& argSent, const nlohmann::json& argRun) {
        // Every guard is checked again here, on the game thread, right before the line runs. A refusal
        // is logged with its reason and changes nothing.
        const auto refuse = [&argSent](const char* argReason) {
            spdlog::info("vanilla_quest_run_refused message_id={} reason={}", argSent.messageId, argReason);
        };
        if (!LoadEpoch::matches(argSent.originEpoch, argSent.sessionId)) {
            refuse("game_replaced");
            return;
        }
        if (generation.load() != argSent.generation) {
            refuse("superseded");
            return;
        }
        const auto infoKey = argRun.value("info", nlohmann::json::object());
        const auto actionId = text(argRun, "action_id");
        auto*      data = RE::TESDataHandler::GetSingleton();
        const auto localId = localFormId(text(infoKey, "form_id"));
        auto*      info = data && localId ? data->LookupForm<RE::TESTopicInfo>(localId, text(infoKey, "plugin")) : nullptr;
        const auto sentOption = info ? std::ranges::find(argSent.options, info->GetFormID(), &SentOption::infoId) : argSent.options.end();
        if (!info || sentOption == argSent.options.end() || actionId.empty()) {
            refuse("not_offered");
            return;
        }
        // Two offered lines with the same words cannot be told apart; neither runs.
        const auto twins = std::ranges::count(argSent.options, sentOption->normalizedPrompt, &SentOption::normalizedPrompt);
        if (twins > 1) {
            refuse("duplicate_prompt");
            return;
        }
        auto* quest = info->parentTopic ? info->parentTopic->ownerQuest : nullptr;
        const auto expected = argRun.value("expected_stage", -1);
        if (!quest || quest->GetFormID() != sentOption->questId || !quest->IsRunning()) {
            refuse("quest_not_running");
            return;
        }
        if (static_cast<int>(quest->GetCurrentStageID()) != expected) {
            refuse("stage_moved");
            return;
        }
        auto* speaker = RE::TESForm::LookupByID<RE::Actor>(argSent.speakerId);
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!speaker || !player || !speaker->Is3DLoaded() || speaker->IsDead()) {
            refuse("speaker_gone");
            return;
        }
        auto*      speakerCell = speaker->GetParentCell();
        auto*      playerCell = player->GetParentCell();
        const bool sameSpace = speakerCell && playerCell &&
            (speakerCell == playerCell || (!speakerCell->IsInteriorCell() && !playerCell->IsInteriorCell()));
        if (!sameSpace || speaker->GetPosition().GetDistance(player->GetPosition()) > Config::get().quests.vanillaDialogueMaxDistance) {
            refuse("speaker_away");
            return;
        }
        if (!QuestDialogue::conditionsPass(info, speaker, quest)) {
            refuse("conditions_failed");
            return;
        }
        {
            std::lock_guard lock(stateMutex);
            if (std::ranges::find(appliedActions, actionId) != appliedActions.end()) {
                refuse("already_applied");
                return;
            }
            appliedActions.push_back(actionId);
            if (appliedActions.size() > MAX_APPLIED_ACTIONS) {
                appliedActions.pop_front();
            }
            // The owner quest and every quest the server says the fragment sets can confirm the run.
            Pending waiting{{{quest->GetFormID(), quest->GetCurrentStageID()}}, actionId};
            for (const auto& set : argRun.value("sets_stages", nlohmann::json::array())) {
                const auto target = set.value("quest", nlohmann::json::object());
                const auto targetId = localFormId(text(target, "form_id"));
                auto*      targetQuest = data && targetId ? data->LookupForm<RE::TESQuest>(targetId, text(target, "plugin")) : nullptr;
                if (targetQuest && targetQuest != quest) {
                    waiting.stagesBefore.emplace_back(targetQuest->GetFormID(), targetQuest->GetCurrentStageID());
                }
            }
            pending = std::move(waiting);
        }

        const auto epoch = argSent.originEpoch;
        QuestDialogue::RunOutcome outcome;
        if (Config::get().quests.vanillaDialogueRunMethod == "say") {
            outcome = QuestDialogue::get().runSay(speaker, info);
            // The game runs the fragments as the line plays; the stage event, or the wait, confirms it.
            std::thread([actionId, epoch]() {
                std::this_thread::sleep_for(CONFIRM_WAIT * 3);
                if (const auto* tasks = SKSE::GetTaskInterface()) {
                    GameTask::add(tasks, [actionId, epoch]() { get().confirm(actionId, epoch); });
                }
            }).detach();
        } else {
            outcome = QuestDialogue::get().runFragments(speaker, info, epoch, [actionId, epoch](bool argFinished) {
                if (argFinished) {
                    get().confirm(actionId, epoch);
                }
            });
        }
        spdlog::info("vanilla_quest_run message_id={} action_id={} info={:08X} quest={} stage_before={} method={} outcome={}", argSent.messageId,
            actionId, info->GetFormID(), quest->GetFormEditorID(), quest->GetCurrentStageID(), Config::get().quests.vanillaDialogueRunMethod,
            static_cast<int>(outcome));
        if (outcome != QuestDialogue::RunOutcome::QUEUED && outcome != QuestDialogue::RunOutcome::NO_FRAGMENT) {
            std::lock_guard lock(stateMutex);
            pending.reset();
        }
    }

    void VanillaQuestDialogue::confirm(const std::string& argActionId, std::uint64_t argEpoch) {
        // The run is confirmed by its quest's stage event (onQuestStage) or by the stage having moved
        // now; otherwise it waits once more and is then logged as unconfirmed.
        std::optional<Pending> waiting;
        {
            std::lock_guard lock(stateMutex);
            if (!pending || pending->actionId != argActionId) {
                return;
            }
            waiting = pending;
        }
        for (const auto& [questId, stageBefore] : waiting->stagesBefore) {
            auto* quest = RE::TESForm::LookupByID<RE::TESQuest>(questId);
            if (LoadEpoch::current() == argEpoch && quest && quest->GetCurrentStageID() != stageBefore) {
                spdlog::info("vanilla_quest_applied action_id={} quest={} stage={} confirmed_by=stage_read", argActionId, quest->GetFormEditorID(),
                    quest->GetCurrentStageID());
                std::lock_guard lock(stateMutex);
                pending.reset();
                return;
            }
        }
        std::thread([argActionId, argEpoch]() {
            std::this_thread::sleep_for(CONFIRM_WAIT);
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                GameTask::add(tasks, [argActionId, argEpoch]() {
                    auto&           self = get();
                    std::lock_guard lock(self.stateMutex);
                    if (self.pending && self.pending->actionId == argActionId) {
                        spdlog::warn("vanilla_quest_unconfirmed action_id={} game_replaced={}", argActionId, LoadEpoch::current() != argEpoch);
                        self.pending.reset();
                    }
                });
            }
        }).detach();
    }

    void VanillaQuestDialogue::onQuestStage(RE::FormID argQuestId, std::uint16_t argStage) {
        // The stage event of the quest a run is waiting for confirms it.
        if (!enabled()) {
            return;
        }
        std::lock_guard lock(stateMutex);
        if (pending && std::ranges::any_of(pending->stagesBefore, [argQuestId](const auto& argEntry) { return argEntry.first == argQuestId; })) {
            spdlog::info("vanilla_quest_applied action_id={} quest={:08X} stage={} confirmed_by=stage_event", pending->actionId, argQuestId, argStage);
            pending.reset();
        }
    }
}

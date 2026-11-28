// Saved NPC activation choices. See NpcActivation.h.

#include "features/npcs/NpcActivation.h"
#include "skyrim/GameTask.h"

#include "features/references/ReferenceResolver.h"
#include "net/ApiClient.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace chim {
    NpcActivation::SessionState NpcActivation::state;

    namespace {
        // The plugin names the server compares, which it stores in lowercase.
        std::string lowerName(std::string_view argText) {
            std::string lowered(argText);
            std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char argChar) { return static_cast<char>(std::tolower(argChar)); });
            return lowered;
        }

        // The text of argObject[argKey], or nothing when it is missing or not a string.
        std::optional<std::string> textField(const nlohmann::json& argObject, const char* argKey) {
            const auto found = argObject.find(argKey);
            if (found == argObject.end() || !found->is_string()) {
                return std::nullopt;
            }
            return found->get<std::string>();
        }

        // The error string of a refusal, or "http_<status>" when the body has none.
        std::string errorOf(const ApiResponse& argResponse) {
            if (argResponse.body.is_object()) {
                if (const auto error = textField(argResponse.body, "error"); error && !error->empty()) {
                    return *error;
                }
            }
            return argResponse.status == 0 ? std::string("no_response") : "http_" + std::to_string(argResponse.status);
        }

        // Reads a saved value written exactly as the server writes it.
        std::optional<NpcActivation::Preference> parseValue(const nlohmann::json& argObject, const char* argKey) {
            const auto text = textField(argObject, argKey);
            if (!text) {
                return std::nullopt;
            }
            if (*text == "automatic") {
                return NpcActivation::Preference::AUTOMATIC;
            }
            if (*text == "always") {
                return NpcActivation::Preference::ALWAYS;
            }
            if (*text == "excluded") {
                return NpcActivation::Preference::EXCLUDED;
            }
            return std::nullopt;
        }

        // The store key of a plugin and local_id pair from an answer, or nothing when either is malformed.
        // local_id is read like a rid and written again by ReferenceResolver, so "12AB" and "000012AB" agree.
        std::optional<std::string> keyFrom(const nlohmann::json& argObject) {
            const auto plugin = textField(argObject, "plugin");
            const auto localText = textField(argObject, "local_id");
            const auto local = localText ? ReferenceResolver::parseRid(*localText) : std::nullopt;
            if (!plugin || plugin->empty() || !local || *local > 0xFFFFFF) {
                return std::nullopt;
            }
            return lowerName(*plugin) + ":" + ReferenceResolver::toRid(*local);
        }

        // True when argBody answers argType for exactly argSession and carries a well-formed witness of the
        // same playthrough. Fills argWitness from it.
        bool echoesSession(const nlohmann::json& argBody, const char* argType, const LoadSession& argSession, NpcActivation::Witness& argWitness) {
            if (!argBody.is_object() || textField(argBody, "type") != argType || textField(argBody, "playthrough_id") != argSession.playthroughId ||
                textField(argBody, "session_id") != argSession.sessionId) {
                return false;
            }
            const auto witness = argBody.find("witness");
            if (witness == argBody.end() || !witness->is_object()) {
                return false;
            }
            const auto revision = witness->find("control_revision");
            if (revision == witness->end() || !revision->is_number_integer() || (revision->is_number_unsigned() && revision->get<std::uint64_t>() > INT64_MAX)) {
                return false;
            }
            argWitness.controlRevision = revision->get<std::int64_t>();
            const auto playthrough = textField(*witness, "playthrough_id");
            if (argWitness.controlRevision < 0 || playthrough != argSession.playthroughId) {
                return false;
            }
            argWitness.playthroughId = *playthrough;
            return true;
        }

        // True when the single-NPC fields of argBody name argKey: the canonical rid that was sent and the
        // same plugin and local FormID.
        bool echoesActor(const nlohmann::json& argBody, const NpcActivation::ActorKey& argKey) {
            const auto rid = textField(argBody, "rid");
            return rid && rid->size() == 8 && ReferenceResolver::parseRid(*rid) == ReferenceResolver::parseRid(argKey.rid) && keyFrom(argBody) == argKey.key;
        }

        // Queues argWork on the game thread, or logs that it was lost.
        void onGameThread(const char* argWhat, std::function<void()> argWork) {
            const auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                spdlog::error("npc_activation_answer_dropped what={} reason=no_task_interface", argWhat);
                return;
            }
            GameTask::add(tasks, std::move(argWork));
        }
    }

    void NpcActivation::requestList(std::function<void()> argOnAlways) {
        // Once per session, and never again on failure: a failed read leaves the [Npcs] policy in force
        // and the server's own gates keep Excluded NPCs out.
        const auto session = LoadEpoch::sessionOf(LoadEpoch::ready());
        if (!session || session->playthroughId.empty()) {
            spdlog::info("npc_activation_list_skipped reason=game_not_ready");
            return;
        }
        {
            std::lock_guard lock(stateMutex);
            auto&           current = stateOf(*session);
            if (current.listRequested) {
                return;
            }
            current.listRequested = true;
        }
        nlohmann::json body = {{"type", READ_TYPE}, {"playthrough_id", session->playthroughId}, {"session_id", session->sessionId}};
        const auto     onAnswer = [session = *session, onAlways = std::move(argOnAlways)](const ApiResponse& argResponse) {
            if (argResponse.withdrawn) {
                spdlog::info("npc_activation_list_withdrawn session_id={}", session.sessionId);
                return;
            }
            if (applyList(session, argResponse.body, argResponse.status) && onAlways) {
                onGameThread("list", [session, onAlways]() {
                    if (LoadEpoch::matches(session)) {
                        onAlways();
                    }
                });
            }
        };
        if (!ApiClient::get().post(PATH, std::move(body), onAnswer, session->localEpoch)) {
            spdlog::warn("npc_activation_list_not_queued session_id={}", session->sessionId);
            return;
        }
        spdlog::info("npc_activation_list_queued session_id={}", session->sessionId);
    }

    bool NpcActivation::applyList(const LoadSession& argSession, const nlohmann::json& argBody, int argStatus) {
        // API worker. 1. Only a 200 for this very session, with its witness, counts.
        // 2. Every entry must be valid and the list complete and within MAX_LISTED; otherwise nothing is
        // applied, so the session never runs on part of the player's choices.
        if (argStatus != 200) {
            spdlog::warn("npc_activation_list_unavailable reason={} status={}", argStatus == 404 ? "unsupported" : "http", argStatus);
            return false;
        }
        Witness witness;
        if (!LoadEpoch::matches(argSession) || !echoesSession(argBody, READ_TYPE, argSession, witness)) {
            spdlog::warn("npc_activation_list_unavailable reason=other_session_or_malformed session_id={}", argSession.sessionId);
            return false;
        }
        const auto truncated = argBody.find("truncated");
        const auto prefs = argBody.find("prefs");
        if (truncated == argBody.end() || !truncated->is_boolean() || truncated->get<bool>() || prefs == argBody.end() || !prefs->is_array() ||
            prefs->size() > MAX_LISTED) {
            spdlog::warn("npc_activation_list_unavailable reason=truncated_or_too_long session_id={}", argSession.sessionId);
            return false;
        }
        std::unordered_map<std::string, Preference> listed;
        for (const auto& entry : *prefs) {
            const auto key = entry.is_object() ? keyFrom(entry) : std::nullopt;
            const auto value = entry.is_object() ? parseValue(entry, "value") : std::nullopt;
            const auto [known, added] = key && value ? listed.emplace(*key, *value) : std::pair{listed.end(), false};
            if (!key || !value || (!added && known->second != *value)) {
                spdlog::warn("npc_activation_list_unavailable reason=malformed_entry session_id={}", argSession.sessionId);
                return false;
            }
        }

        std::size_t always = 0;
        {
            // A value already read or written for one NPC in this session is newer than the list and stays.
            std::lock_guard lock(stateMutex);
            if (state.session != argSession) {
                return false;
            }
            for (const auto& [key, value] : listed) {
                state.values.emplace(key, value);
                always += value == Preference::ALWAYS ? 1 : 0;
            }
        }
        spdlog::info("npc_activation_list_applied count={} always={} control_revision={} session_id={}", listed.size(), always, witness.controlRevision,
            argSession.sessionId);
        return always > 0;
    }

    bool NpcActivation::readOne(const ActorKey& argKey, const LoadSession& argSession, ReadCallback argCallback) {
        // The answer must echo the session and the NPC that were asked about. A matching value replaces
        // what the session knew and ends any uncertainty a failed edit left on this NPC.
        if (!LoadEpoch::matches(argSession) || argSession.playthroughId.empty()) {
            return false;
        }
        {
            // The store follows this session from now on, so the answer has a state to land in.
            std::lock_guard lock(stateMutex);
            stateOf(argSession);
        }
        nlohmann::json body = {{"type", READ_TYPE}, {"playthrough_id", argSession.playthroughId}, {"session_id", argSession.sessionId}, {"rid", argKey.rid},
            {"plugin", argKey.plugin}};
        const auto     onAnswer = [argKey, argSession, callback = std::move(argCallback)](const ApiResponse& argResponse) {
            ReadResult result;
            if (argResponse.withdrawn) {
                result.reason = "withdrawn";
            } else if (argResponse.status == 404) {
                result.outcome = ReadResult::Outcome::UNSUPPORTED;
                result.reason = "unsupported";
            } else if (argResponse.status != 200) {
                result.reason = errorOf(argResponse);
            } else if (const auto value = parseValue(argResponse.body, "value");
                value && echoesSession(argResponse.body, READ_TYPE, argSession, result.witness) && echoesActor(argResponse.body, argKey)) {
                std::lock_guard lock(stateMutex);
                if (state.session == argSession && LoadEpoch::matches(argSession)) {
                    state.values[argKey.key] = *value;
                    state.uncertain.erase(argKey.key);
                    result.outcome = ReadResult::Outcome::READ;
                    result.value = *value;
                } else {
                    result.reason = "other_session";
                }
            } else {
                result.reason = "malformed_answer";
            }
            spdlog::info("npc_activation_read rid={} outcome={} value={} reason={}", argKey.rid, static_cast<int>(result.outcome), valueName(result.value),
                result.reason);
            onGameThread("read", [callback, result]() { callback(result); });
        };
        return ApiClient::get().post(PATH, std::move(body), onAnswer, argSession.localEpoch);
    }

    bool NpcActivation::write(const ActorKey& argKey, const LoadSession& argSession, const Witness& argWitness, Preference argExpected, Preference argValue,
        WriteCallback argCallback) {
        // 1. The NPC is uncertain before the request is queued, so readiness cannot rely on the old value
        // while the write is on its way.
        // 2. Only a definite answer settles it again. A missing, failed or unreadable answer keeps it
        // uncertain until the next read of that NPC; the write itself is never repeated.
        if (!LoadEpoch::matches(argSession) || argSession.playthroughId.empty()) {
            return false;
        }
        {
            std::lock_guard lock(stateMutex);
            stateOf(argSession).uncertain.insert(argKey.key);
        }
        nlohmann::json body = {{"type", SET_TYPE}, {"playthrough_id", argSession.playthroughId}, {"session_id", argSession.sessionId}, {"rid", argKey.rid},
            {"plugin", argKey.plugin}, {"witness", {{"control_revision", argWitness.controlRevision}, {"playthrough_id", argWitness.playthroughId}}},
            {"expected", valueName(argExpected)}, {"value", valueName(argValue)}};
        const auto     onAnswer = [argKey, argSession, argValue, callback = std::move(argCallback)](const ApiResponse& argResponse) {
            WriteResult result;
            Witness     witness;
            const auto  error = errorOf(argResponse);
            const auto  changed = argResponse.body.is_object() ? argResponse.body.find("changed") : argResponse.body.end();
            if (argResponse.withdrawn) {
                result.outcome = WriteResult::Outcome::NOT_CHANGED;
                result.reason = "withdrawn";
            } else if (argResponse.status == 200) {
                const bool valid = parseValue(argResponse.body, "value") == argValue && changed != argResponse.body.end() && changed->is_boolean() &&
                                   echoesSession(argResponse.body, SET_TYPE, argSession, witness) && echoesActor(argResponse.body, argKey);
                result.outcome = valid ? WriteResult::Outcome::SAVED : WriteResult::Outcome::UNKNOWN;
                result.changed = valid && changed->get<bool>();
                result.reason = valid ? std::string() : std::string("malformed_answer");
            } else if (argResponse.status == 409) {
                // A stale witness or session is refused before any write; only a changed saved value is a
                // conflict, and any other 409 is not understood.
                result.reason = error;
                if (error == "stale_load" || error == "stale_session" || error == "inactive_playthrough") {
                    result.outcome = WriteResult::Outcome::NOT_CHANGED;
                } else {
                    result.outcome = error == "stale_preference" ? WriteResult::Outcome::CONFLICT : WriteResult::Outcome::UNKNOWN;
                }
            } else if (argResponse.status >= 400 && argResponse.status < 500) {
                result.outcome = WriteResult::Outcome::NOT_CHANGED;
                result.reason = argResponse.status == 404 ? std::string("unsupported") : error;
            } else {
                result.reason = error;
            }
            {
                std::lock_guard lock(stateMutex);
                if (state.session == argSession) {
                    if (result.outcome == WriteResult::Outcome::SAVED) {
                        state.values[argKey.key] = argValue;
                    }
                    if (result.outcome == WriteResult::Outcome::SAVED || result.outcome == WriteResult::Outcome::NOT_CHANGED) {
                        state.uncertain.erase(argKey.key);
                    }
                }
            }
            spdlog::info("npc_activation_set rid={} value={} status={} outcome={} changed={} reason={}", argKey.rid, valueName(argValue), argResponse.status,
                static_cast<int>(result.outcome), result.changed, result.reason);
            onGameThread("set", [callback, result]() { callback(result); });
        };
        if (!ApiClient::get().post(PATH, std::move(body), onAnswer, argSession.localEpoch)) {
            // Nothing was sent, so the NPC is as certain as it was before.
            std::lock_guard lock(stateMutex);
            if (state.session == argSession) {
                state.uncertain.erase(argKey.key);
            }
            return false;
        }
        spdlog::info("npc_activation_set_queued rid={} expected={} value={} control_revision={}", argKey.rid, valueName(argExpected), valueName(argValue),
            argWitness.controlRevision);
        return true;
    }

    std::optional<NpcActivation::ActorKey> NpcActivation::keyOf(RE::Actor* argActor) {
        // A run-time (FF) FormID is reused by the game, so no lasting choice can belong to it.
        if (!argActor) {
            return std::nullopt;
        }
        const auto formId = argActor->GetFormID();
        if (ReferenceResolver::isRuntimeForm(formId)) {
            return std::nullopt;
        }
        // A name the server would trim, lowercase differently or refuse cannot be keyed the same on both sides.
        auto       plugin = ReferenceResolver::owningPlugin(formId);
        const bool printable = std::all_of(plugin.begin(), plugin.end(), [](unsigned char argChar) { return argChar >= 0x20 && argChar < 0x7F; });
        if (plugin.empty() || plugin.size() > MAX_PLUGIN_LENGTH || !printable || plugin.front() == ' ' || plugin.back() == ' ') {
            if (!plugin.empty()) {
                spdlog::info("npc_activation_key_skipped rid={} reason=unsupported_plugin_name", ReferenceResolver::toRid(formId));
            }
            return std::nullopt;
        }
        const auto localId = ReferenceResolver::toRid(ReferenceResolver::localFormId(formId));
        auto       key = lowerName(plugin) + ":" + localId;
        return ActorKey{ReferenceResolver::toRid(formId), std::move(plugin), localId, std::move(key)};
    }

    NpcActivation::Saved NpcActivation::savedFor(const std::string& argKey) {
        // Choices of an earlier session are never used, even before the next session replaced them.
        std::lock_guard lock(stateMutex);
        Saved           saved;
        if (argKey.empty() || !LoadEpoch::matches(state.session)) {
            return saved;
        }
        if (const auto found = state.values.find(argKey); found != state.values.end()) {
            saved.value = found->second;
            saved.known = true;
        }
        saved.uncertain = state.uncertain.contains(argKey);
        return saved;
    }

    NpcActivation::Saved NpcActivation::savedFor(RE::Actor* argActor) {
        // FF actors and actors without a plugin never have a saved choice.
        const auto key = keyOf(argActor);
        return key ? savedFor(key->key) : Saved();
    }

    std::string_view NpcActivation::valueName(Preference argValue) {
        // The exact values the server accepts and returns.
        switch (argValue) {
            case Preference::ALWAYS:
                return "always";
            case Preference::EXCLUDED:
                return "excluded";
            case Preference::AUTOMATIC:
                break;
        }
        return "automatic";
    }

    NpcActivation::SessionState& NpcActivation::stateOf(const LoadSession& argSession) {
        // Game thread only, for the ready session: a new session starts with nothing known.
        if (state.session != argSession) {
            state = SessionState();
            state.session = argSession;
        }
        return state;
    }
}

#include "features/dialogue/DialogueRequests.h"
#include "features/narrator/NarratorDialogue.h"

#include "audio/WavData.h"
#include "core/Text.h"
#include "features/context/ContextEvents.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/WorldObservation.h"
#include "features/speech/SpeakerManager.h"
#include "ui/ChatView.h"
#include "net/ApiClient.h"

#include <Windows.h>
#include <wincrypt.h>

namespace chim {
    namespace {
        using Operation = NarratorCheckpoint::Operation;
        using Manifest = NarratorCheckpoint::Manifest;
        using Json = nlohmann::json;

        constexpr auto PATH = "/api/v1/narrator/checkpoint";
        constexpr auto MESSAGE_PATH = "/api/v1/messages/";
        constexpr std::size_t MAX_AUDIO = 4 * 1024 * 1024;
        std::atomic<std::uint64_t> targetEpoch{0};

        struct PendingReply {
            Operation operation;
            std::string id;
            std::uint64_t admission;
            bool fetching = false;
        };

        std::mutex pendingMutex;
        std::optional<PendingReply> pending;
        std::uint64_t statusEpoch = 0;
        std::uint64_t statusTake = 0;
        std::string statusText;

        std::string field(const Json& argBody, const std::string& argField) {
            if (argBody.is_object()) {
                const auto value = argBody.find(argField);
                if (value != argBody.end() && value->is_string()) {
                    return value->get<std::string>();
                }
            }
            return {};
        }

        // Each response must echo the frozen identifiers; never use whichever load is current later.
        bool matches(const Json& argBody, const Operation& argOperation, std::string_view argId) {
            return argBody.is_object() && argBody.contains("parent") && argBody.contains("operation_id") &&
                   (argOperation.parent.empty() ? argBody["parent"].is_null() : field(argBody, "parent") == argOperation.parent) &&
                   (argId.empty() ? argBody["operation_id"].is_null() : field(argBody, "operation_id") == argId) &&
                   field(argBody, "session_id") == argOperation.session.sessionId &&
                   field(argBody, "playthrough_id") == argOperation.session.playthroughId &&
                   NarratorCheckpoint::current(argOperation);
        }

        // Only capture notices carry a take ID. Other narrator statuses belong to their operation.
        void setStatus(const Operation& argOperation, std::string_view argText, std::uint64_t argTake = 0) {
            std::lock_guard lock(pendingMutex);
            if (NarratorCheckpoint::current(argOperation)) {
                statusEpoch = argOperation.session.localEpoch;
                statusTake = argTake;
                statusText = argText;
            }
        }

        std::optional<Manifest> manifestOf(const Json& argBody) {
            const auto token = field(argBody, "token");
            const auto narrator = field(argBody, "selected");
            const auto narrators = argBody.find("narrators");
            if (!Uuid::isValid(token) || !Uuid::isValid(narrator) || narrators == argBody.end() || !narrators->is_object()) {
                return std::nullopt;
            }
            const auto entry = narrators->find(narrator);
            if (entry == narrators->end() || !entry->is_object()) {
                return std::nullopt;
            }
            const auto definition = field(*entry, "definition_id");
            const auto settings = entry->find("settings");
            const auto name = settings == entry->end() ? std::string() : field(*settings, "name");
            if (!Uuid::isValid(definition) || name.empty() || name.size() > 120) {
                return std::nullopt;
            }
            const auto history = argBody.find("history");
            if (history == argBody.end() || !history->is_array() || history->size() > 32 || narrators->size() > 32) {
                return std::nullopt;
            }
            return Manifest{token, narrator, definition, name, *narrators, *history};
        }

        Json request(const Operation& argOperation, const char* argAction, const std::string& argId = {}) {
            Json body{{"action", argAction}, {"playthrough_id", argOperation.session.playthroughId},
                {"session_id", argOperation.session.sessionId}, {"parent", argOperation.parent.empty() ? Json(nullptr) : Json(argOperation.parent)}};
            if (!argId.empty()) {
                body["operation_id"] = argId;
            }
            return body;
        }

        void discardReply(const Operation& argOperation, const std::string& argId) {
            std::lock_guard lock(pendingMutex);
            if (pending && pending->id == argId && pending->operation.session == argOperation.session) {
                pending.reset();
            }
        }

        std::shared_ptr<const WavData> parseAudio(const Json& argBody) {
            const auto audio = field(argBody, "audio");
            if (audio.empty() || audio.size() > ((MAX_AUDIO + 2) / 3) * 4) {
                return {};
            }
            DWORD size = 0;
            if (!CryptStringToBinaryA(audio.data(), static_cast<DWORD>(audio.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                    nullptr, &size, nullptr, nullptr) || size == 0 || size > MAX_AUDIO) {
                return {};
            }
            std::string bytes(size, '\0');
            if (!CryptStringToBinaryA(audio.data(), static_cast<DWORD>(audio.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                    reinterpret_cast<BYTE*>(bytes.data()), &size, nullptr, nullptr)) {
                return {};
            }
            bytes.resize(size);
            std::string error;
            const auto wav = WavData::parse(std::move(bytes), error);
            return wav && wav->durationSeconds() <= 30.0 ? wav : nullptr;
        }

        void present(const PendingReply& argReply, const ApiResponse& argResponse) {
            const auto& operation = argReply.operation;
            if (!ChatView::narratorAdmissionCurrent(argReply.admission)) {
                return;
            }
            if (argResponse.status != 200 || !matches(argResponse.body, operation, argReply.id)) {
                setStatus(operation, "The narrator reply is no longer available.");
                return;
            }
            auto child = manifestOf(argResponse.body);
            const auto text = field(argResponse.body, "reply");
            if (!child || child->token == operation.parent || child->narratorId != operation.applied->narratorId ||
                child->definitionId != operation.applied->definitionId || text.empty() || text.size() > 1024) {
                return;
            }
            const auto wav = parseAudio(argResponse.body);
            if (!wav || !NarratorCheckpoint::current(operation)) {
                setStatus(operation, "The narrator audio is unavailable.");
                return;
            }
            SpeechLine line;
            line.text = text;
            line.utteranceId = argReply.id;
            line.originEpoch = operation.session.localEpoch;
            line.microphoneEpoch = SpeakerManager::get().microphoneEpoch();
            line.narrator = NarratorPresentation{child->name, wav, argReply.admission, [operation, admission = argReply.admission]() {
                return NarratorCheckpoint::current(operation) && ChatView::narratorAdmissionCurrent(admission);
            }};
            line.onEnded = [operation, admission = argReply.admission, child = std::move(*child)](SpeechOutcome argOutcome) {
                if (argOutcome == SpeechOutcome::OUTPUT_COMPLETED) {
                    ChatView::withNarratorAdmission(admission, false, [&]() { return NarratorCheckpoint::apply(operation, child); });
                } else {
                    setStatus(operation, "The narrator reply could not be played.");
                }
            };
            if (!SpeakerManager::get().say(std::move(line))) {
                setStatus(operation, "The narrator reply could not be queued for playback.");
            }
        }

        // Capture only plain location values, and only when the caller is on the engine thread.
        Json currentScene() {
            if (!ActorCondition::onMainThread()) {
                return nullptr;
            }
            const auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player) {
                return nullptr;
            }
            const auto snapshot = WorldObservation::read(player->GetCurrentLocation(), player->GetParentCell());
            auto scene = ContextEvents::locationJson(snapshot);
            scene.erase("location_rid");
            scene.erase("cell_rid");
            for (const auto* key : {"name", "hold"}) {
                if (scene.contains(key)) {
                    scene[key] = Text::limit(scene[key].get<std::string>(), 256);
                }
            }
            return scene.empty() ? Json(nullptr) : std::move(scene);
        }

        bool generate(Operation argOperation, Json argScene, std::uint64_t argAdmission, bool argCommentary = false, bool argVoice = false) {
            if (!argOperation.applied || !NarratorCheckpoint::current(argOperation) || !ChatView::narratorAdmissionCurrent(argAdmission)) {
                return false;
            }
            const auto id = Uuid::random();
            auto body = request(argOperation, "generate", id);
            body["narrator_id"] = argOperation.applied->narratorId;
            if (argCommentary) {
                body["commentary"] = true;
            }
            if (!argScene.is_null()) {
                body["scene"] = std::move(argScene);
            }
            {
                std::lock_guard lock(pendingMutex);
                if (!NarratorCheckpoint::current(argOperation)) {
                    return false;
                }
                pending = PendingReply{argOperation, id, argAdmission};
            }
            const auto post = [&]() {
                if (argVoice && (!NarratorDialogue::isTarget(argOperation.session) || !NarratorCheckpoint::current(argOperation))) {
                    return false;
                }
                return ApiClient::get().post(PATH, std::move(body), [operation = argOperation, id](const ApiResponse& argResponse) {
                    if (argResponse.status != 202) {
                        discardReply(operation, id);
                        setStatus(operation, "The narrator model or voice is unavailable.");
                    }
                }, argOperation.session.localEpoch);
            };
            const auto queued = argVoice ? ChatView::withNarratorAdmission(argAdmission, true, post) : post();
            if (!queued) {
                discardReply(argOperation, id);
            }
            return queued;
        }

        bool mutate(const LoadSession& argSession, const char* argAction, std::string argNarrator, std::string_view argExpectedParent, Json argSettings = {}) {
            if (!Uuid::isValid(argNarrator)) {
                return false;
            }
            const auto operation = NarratorCheckpoint::begin(argSession, true, argExpectedParent);
            if (!operation) {
                return false;
            }
            setStatus(*operation, {});
            SpeakerManager::get().stopObsoleteNarrator();
            if (!operation->parent.empty() && !operation->applied) {
                NarratorCheckpoint::abandon(*operation);
                return false;
            }
            const auto id = Uuid::random();
            auto body = request(*operation, argAction, id);
            body["narrator_id"] = std::move(argNarrator);
            if (!argSettings.is_null()) {
                body["settings"] = std::move(argSettings);
            }
            const auto queued = ApiClient::get().post(PATH, std::move(body), [operation = *operation, id](const ApiResponse& argResponse) {
                if (argResponse.status == 200 && matches(argResponse.body, operation, id)) {
                    if (auto child = manifestOf(argResponse.body)) {
                        if (NarratorCheckpoint::apply(operation, std::move(*child))) {
                            return;
                        }
                    }
                }
                setStatus(operation, "The narrator change could not be saved.");
                NarratorCheckpoint::abandon(operation);
            }, argSession.localEpoch);
            if (!queued) {
                NarratorCheckpoint::abandon(*operation);
            }
            return queued;
        }
    }

    void NarratorDialogue::onLoad(const LoadSession& argSession) {
        if (NarratorCheckpoint::view(argSession)) {
            return;
        }
        const auto operation = NarratorCheckpoint::begin(argSession, true);
        if (!operation) {
            return;
        }
        if (operation->parent.empty()) {
            NarratorCheckpoint::abandon(*operation);
            return;
        }
        const auto queued = ApiClient::get().post(PATH, request(*operation, "resolve"), [operation = *operation](const ApiResponse& argResponse) {
            if (argResponse.status == 200 && matches(argResponse.body, operation, {})) {
                if (auto saved = manifestOf(argResponse.body)) {
                    setStatus(operation, {});
                    if (NarratorCheckpoint::restore(operation, std::move(*saved))) {
                        return;
                    }
                }
            }
            setStatus(operation, "The saved narrator is unavailable. Reopen chat to retry.");
            NarratorCheckpoint::abandon(operation);
        }, argSession.localEpoch);
        if (!queued) {
            NarratorCheckpoint::abandon(*operation);
        }
    }

    // Uses the existing pending reply; no new narrator state.
    bool NarratorDialogue::hasPendingReply() {
        std::lock_guard lock(pendingMutex);
        return pending && NarratorCheckpoint::current(pending->operation);
    }

    void NarratorDialogue::onMessageAvailable(const Json& argFrame) {
        if (field(argFrame, "message_type") != "narrator" || !argFrame.contains("message_id") ||
            !argFrame["message_id"].is_number_integer()) {
            return;
        }
        const auto epoch = LoadEpoch::ready();
        if (epoch == 0) {
            return;
        }
        const auto id = argFrame["message_id"].get<std::int64_t>();
        if (id < 1) {
            return;
        }
        ApiClient::get().get(MESSAGE_PATH + std::to_string(id), [epoch](const ApiResponse& argResponse) {
            if (argResponse.status != 200 || !argResponse.body.is_object() || !argResponse.body.contains("payload")) {
                return;
            }
            const auto& notice = argResponse.body["payload"];
            std::optional<PendingReply> reply;
            {
                std::lock_guard lock(pendingMutex);
                if (!pending || pending->fetching || pending->operation.session.localEpoch != epoch ||
                    field(notice, "session_id") != pending->operation.session.sessionId ||
                    field(notice, "playthrough_id") != pending->operation.session.playthroughId ||
                    field(notice, "operation_id") != pending->id || !NarratorCheckpoint::current(pending->operation)) {
                    return;
                }
                pending->fetching = true;
                reply = *pending;
            }
            if (field(notice, "outcome") != "ready") {
                discardReply(reply->operation, reply->id);
                setStatus(reply->operation, "The narrator could not prepare a reply.");
                return;
            }
            const auto body = request(reply->operation, "reply", reply->id);
            if (!ApiClient::get().post(PATH, body, [reply = *reply](const ApiResponse& argResult) {
                    present(reply, argResult);
                    discardReply(reply.operation, reply.id);
                }, epoch)) {
                discardReply(reply->operation, reply->id);
            }
        }, epoch);
    }

    void NarratorDialogue::cancel(const LoadSession& argSession) {
        {
            std::lock_guard lock(pendingMutex);
            NarratorCheckpoint::cancel(argSession);
            if (pending && pending->operation.session == argSession) {
                pending.reset();
            }
        }
        SpeakerManager::get().stopObsoleteNarrator();
    }

    void NarratorDialogue::setTarget(const LoadSession& argSession, bool argNarrator) {
        if (LoadEpoch::matches(argSession)) {
            targetEpoch = argNarrator ? argSession.localEpoch : 0;
        }
    }

    bool NarratorDialogue::isTarget(const LoadSession& argSession) {
        return targetEpoch.load() == argSession.localEpoch && LoadEpoch::matches(argSession);
    }

    std::string NarratorDialogue::status(const LoadSession& argSession) {
        std::lock_guard lock(pendingMutex);
        return statusEpoch == argSession.localEpoch ? std::string(statusText) : std::string();
    }

    std::optional<NarratorDialogue::Turn> NarratorDialogue::begin(const LoadSession& argSession, std::string_view argExpectedTarget) {
        return beginTurn(argSession, argExpectedTarget, ChatView::narratorAdmission(), false);
    }

    // Freeze the press's admission without substituting a newer foreground or load.
    std::optional<NarratorDialogue::Turn> NarratorDialogue::beginVoice(const LoadSession& argSession, std::uint64_t argAdmission) {
        return beginTurn(argSession, {}, argAdmission, true);
    }

    std::optional<NarratorDialogue::Turn> NarratorDialogue::beginTurn(const LoadSession& argSession, std::string_view argExpectedTarget,
        std::uint64_t argAdmission, bool argVoice) {
        std::optional<Operation> operation;
        ChatView::withNarratorAdmission(argAdmission, argVoice, [&]() {
            if (!LoadEpoch::matches(argSession) || (argVoice && !isTarget(argSession))) {
                return false;
            }
            operation = NarratorCheckpoint::begin(argSession, false, {}, argExpectedTarget);
            return operation.has_value();
        });
        if (operation) {
            setStatus(*operation, {});
            SpeakerManager::get().stopObsoleteNarrator();
        }
        return operation && operation->applied ? std::optional<Turn>(Turn{std::move(*operation), argAdmission}) : std::nullopt;
    }

    // An owned-state check for capture and transcription, with no engine scene or actor lookup.
    bool NarratorDialogue::voiceCurrent(const Turn& argTurn) {
        return isTarget(argTurn.checkpoint.session) && NarratorCheckpoint::current(argTurn.checkpoint) &&
            ChatView::narratorVoiceAdmissionCurrent(argTurn.admission);
    }

    // Keep the capture notice attached to the take that produced it.
    void NarratorDialogue::voiceStatus(const Turn& argTurn, std::uint64_t argTake, std::string_view argText) {
        if (voiceCurrent(argTurn)) {
            setStatus(argTurn.checkpoint, argText, argTake);
        }
    }

    // Retirement cannot clear a newer take's notice or an unrelated operation's status.
    void NarratorDialogue::retireVoiceStatus(std::uint64_t argTake) {
        std::lock_guard lock(pendingMutex);
        if (argTake != 0 && statusTake == argTake) {
            statusTake = 0;
            statusText.clear();
        }
    }

    bool NarratorDialogue::sendLine(Turn argTurn, std::string argText) {
        return sendInput(std::move(argTurn), std::move(argText), {});
    }

    bool NarratorDialogue::sendVoice(Turn argTurn, std::string argText, VoiceCommit argCommit) {
        return argCommit && sendInput(std::move(argTurn), std::move(argText), std::move(argCommit));
    }

    // Voice deliberately omits scene. Input applies under the original admission before generating.
    bool NarratorDialogue::sendInput(Turn argTurn, std::string argText, VoiceCommit argCommit) {
        DialogueRequests::invalidateCompanionComment();
        const bool voice = static_cast<bool>(argCommit);
        auto& operation = argTurn.checkpoint;
        if (!operation.applied || argText.empty() || !NarratorCheckpoint::current(operation) ||
            !ChatView::narratorAdmissionCurrent(argTurn.admission)) {
            return false;
        }
        const auto id = Uuid::random();
        auto body = request(operation, "input", id);
        body["narrator_id"] = operation.applied->narratorId;
        body["text"] = std::move(argText);
        const auto epoch = operation.session.localEpoch;
        auto scene = voice ? Json(nullptr) : currentScene();
        const auto admission = argTurn.admission;
        const auto post = [&]() {
            if (voice && (!isTarget(operation.session) || !NarratorCheckpoint::current(operation))) {
                return false;
            }
            return ApiClient::get().post(PATH, std::move(body),
                [operation = std::move(operation), id, admission, scene = std::move(scene), commit = std::move(argCommit)](const ApiResponse& argResponse) mutable {
                    if (argResponse.status != 200 || !matches(argResponse.body, operation, id)) {
                        setStatus(operation, "The narrator input could not be saved.");
                        return;
                    }
                    auto child = manifestOf(argResponse.body);
                    if (!child || child->narratorId != operation.applied->narratorId ||
                        child->definitionId != operation.applied->definitionId) {
                        return;
                    }
                    const auto apply = [&]() {
                        const bool applied = commit ? ChatView::withNarratorAdmission(admission, true, [&]() {
                            return isTarget(operation.session) && NarratorCheckpoint::apply(operation, *child);
                        }) : NarratorCheckpoint::apply(operation, *child);
                        if (applied) {
                            operation.parent = child->token;
                            setStatus(operation, {});
                            if (!generate(operation, std::move(scene), admission, false, static_cast<bool>(commit))) {
                                setStatus(operation, "The narrator reply could not be queued.");
                            }
                        }
                        return applied;
                    };
                    if (commit) {
                        commit(apply);
                    } else {
                        apply();
                    }
                }, epoch);
        };
        return voice ? ChatView::withNarratorAdmission(admission, true, post) : post();
    }

    bool NarratorDialogue::requestCommentary(Turn argTurn) {
        DialogueRequests::invalidateCompanionComment();
        auto scene = currentScene();
        return !scene.is_null() && generate(std::move(argTurn.checkpoint), std::move(scene), argTurn.admission, true);
    }

    bool NarratorDialogue::edit(const LoadSession& argSession, std::string argNarrator, Json argSettings, std::string_view argExpectedParent) {
        return mutate(argSession, "edit", std::move(argNarrator), argExpectedParent, std::move(argSettings));
    }

    bool NarratorDialogue::select(const LoadSession& argSession, std::string argNarrator, std::string_view argExpectedParent) {
        return mutate(argSession, "select", std::move(argNarrator), argExpectedParent);
    }
}

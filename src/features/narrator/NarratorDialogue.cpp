#include "features/narrator/NarratorDialogue.h"

#include "audio/WavData.h"
#include "core/Text.h"
#include "features/context/ContextEvents.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/WorldObservation.h"
#include "features/speech/SpeakerManager.h"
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
        };

        std::mutex pendingMutex;
        std::optional<PendingReply> pending;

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
            if (argResponse.status != 200 || !matches(argResponse.body, operation, argReply.id)) {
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
                return;
            }
            SpeechLine line;
            line.text = text;
            line.utteranceId = argReply.id;
            line.originEpoch = operation.session.localEpoch;
            line.microphoneEpoch = SpeakerManager::get().microphoneEpoch();
            line.narrator = NarratorPresentation{child->name, wav, [operation]() { return NarratorCheckpoint::current(operation); }};
            line.onEnded = [operation, child = std::move(*child)](SpeechOutcome argOutcome) {
                if (argOutcome == SpeechOutcome::OUTPUT_COMPLETED) {
                    NarratorCheckpoint::apply(operation, child);
                }
            };
            SpeakerManager::get().say(std::move(line));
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

        bool generate(Operation argOperation, Json argScene, bool argCommentary = false) {
            if (!argOperation.applied || !NarratorCheckpoint::current(argOperation)) {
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
                pending = PendingReply{argOperation, id};
            }
            const auto queued = ApiClient::get().post(PATH, std::move(body), [operation = argOperation, id](const ApiResponse& argResponse) {
                if (argResponse.status != 202) {
                    discardReply(operation, id);
                }
            }, argOperation.session.localEpoch);
            if (!queued) {
                discardReply(argOperation, id);
            }
            return queued;
        }

        bool mutate(const LoadSession& argSession, const char* argAction, std::string argNarrator, Json argSettings = {}) {
            if (!Uuid::isValid(argNarrator)) {
                return false;
            }
            const auto operation = NarratorCheckpoint::begin(argSession, true);
            if (!operation) {
                return false;
            }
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
                    if (NarratorCheckpoint::restore(operation, std::move(*saved))) {
                        return;
                    }
                }
            }
            NarratorCheckpoint::abandon(operation);
        }, argSession.localEpoch);
        if (!queued) {
            NarratorCheckpoint::abandon(*operation);
        }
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
                if (!pending || pending->operation.session.localEpoch != epoch ||
                    !matches(notice, pending->operation, pending->id)) {
                    return;
                }
                reply = std::move(pending);
                pending.reset();
            }
            if (field(notice, "outcome") != "ready" || !NarratorCheckpoint::current(reply->operation)) {
                return;
            }
            const auto body = request(reply->operation, "reply", reply->id);
            ApiClient::get().post(PATH, body, [reply = *reply](const ApiResponse& argResult) {
                present(reply, argResult);
            }, epoch);
        }, epoch);
    }

    void NarratorDialogue::cancel(const LoadSession& argSession) {
        NarratorCheckpoint::cancel(argSession);
        SpeakerManager::get().stopObsoleteNarrator();
        std::lock_guard lock(pendingMutex);
        if (pending && pending->operation.session == argSession) {
            pending.reset();
        }
    }

    void NarratorDialogue::setTarget(const LoadSession& argSession, bool argNarrator) {
        if (LoadEpoch::matches(argSession)) {
            targetEpoch = argNarrator ? argSession.localEpoch : 0;
        }
    }

    bool NarratorDialogue::isTarget(const LoadSession& argSession) {
        return targetEpoch.load() == argSession.localEpoch && LoadEpoch::matches(argSession);
    }

    std::optional<Operation> NarratorDialogue::begin(const LoadSession& argSession) {
        auto operation = NarratorCheckpoint::begin(argSession);
        if (operation) {
            SpeakerManager::get().stopObsoleteNarrator();
        }
        return operation && operation->applied ? std::move(operation) : std::nullopt;
    }

    bool NarratorDialogue::sendLine(Operation argOperation, std::string argText) {
        if (!argOperation.applied || argText.empty() || !NarratorCheckpoint::current(argOperation)) {
            return false;
        }
        const auto id = Uuid::random();
        auto body = request(argOperation, "input", id);
        body["narrator_id"] = argOperation.applied->narratorId;
        body["text"] = std::move(argText);
        const auto epoch = argOperation.session.localEpoch;
        return ApiClient::get().post(PATH, std::move(body), [operation = std::move(argOperation), id, scene = currentScene()](const ApiResponse& argResponse) mutable {
            if (argResponse.status != 200 || !matches(argResponse.body, operation, id)) {
                return;
            }
            auto child = manifestOf(argResponse.body);
            if (!child || child->narratorId != operation.applied->narratorId ||
                child->definitionId != operation.applied->definitionId || !NarratorCheckpoint::apply(operation, *child)) {
                return;
            }
            operation.parent = child->token;
            generate(std::move(operation), std::move(scene));
        }, epoch);
    }

    bool NarratorDialogue::requestCommentary(Operation argOperation) {
        auto scene = currentScene();
        return !scene.is_null() && generate(std::move(argOperation), std::move(scene), true);
    }

    bool NarratorDialogue::edit(const LoadSession& argSession, std::string argNarrator, Json argSettings) {
        return mutate(argSession, "edit", std::move(argNarrator), std::move(argSettings));
    }

    bool NarratorDialogue::select(const LoadSession& argSession, std::string argNarrator) {
        return mutate(argSession, "select", std::move(argNarrator));
    }
}

// The automatic director's quiet moments: one small request at most every 30 seconds of a quiet world,
// answered at once by the server with a skip or an offered scene. See DirectorMoment.h.
#include "features/dialogue/DirectorMoment.h"

#include "core/LoadEpoch.h"
#include "core/Uuid.h"
#include "features/connection/ServerHandshake.h"
#include "features/context/ContextEvents.h"
#include "features/dialogue/DialogueRequests.h"
#include "features/dialogue/DirectorSceneRequest.h"
#include "features/references/ReferenceResolver.h"
#include "features/saves/SaveState.h"
#include "net/ApiClient.h"
#include "net/ServerSocket.h"
#include "skyrim/ActorCondition.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace chim {
    namespace {
        using Clock = std::chrono::steady_clock;
        // How long the world must be quiet before a moment is reported, and how often one is reported.
        constexpr auto QUIET_TIME = std::chrono::seconds(10);
        constexpr auto INTERVAL = std::chrono::seconds(30);
        // A server with the director switched off, or without the route, is asked again only after this.
        constexpr auto OFF_BACKOFF = std::chrono::minutes(5);
        // The server keeps an offer 20 seconds; the scene request must be sent well before that.
        constexpr auto OFFER_LIFETIME = std::chrono::seconds(12);
        constexpr std::size_t MAX_ROSTER = 6;

        // One reported moment: the NPCs it named, frozen on the game thread.
        struct Asked {
            std::string chainId;
            LoadSession session;
            std::uint64_t connection = 0;
            std::vector<DirectorSceneRequest::MomentActor> roster;
        };

        // The scene the server offered, waiting for the next game-thread poll.
        struct Offer {
            std::string momentId;
            LoadSession session;
            std::uint64_t connection = 0;
            std::vector<DirectorSceneRequest::MomentActor> cast;
            Clock::time_point expires;
        };

        // Game thread only.
        std::optional<Clock::time_point> quietSince;
        Clock::time_point nextMoment{};
        // Written by the API worker, read by the game thread.
        std::atomic_bool inFlight{false};
        std::atomic<std::int64_t> backoffUntil{0};
        std::mutex offerMutex;
        std::optional<Offer> offer;

        std::int64_t ticks(Clock::time_point argTime) { return argTime.time_since_epoch().count(); }

        // API worker. Keeps an offered scene whose roster is a subset of the asked one, in the offered order.
        void onAnswer(const Asked& argAsked, const ApiResponse& argResponse) {
            inFlight = false;
            if (argResponse.withdrawn || !argResponse.connected) {
                return;
            }
            if (argResponse.status == 404 || argResponse.status == 405) {
                backoffUntil = ticks(Clock::now() + OFF_BACKOFF);
                return;
            }
            if (argResponse.status != 200 || !argResponse.body.is_object()) {
                spdlog::info("director_moment_failed chain={} status={}", argAsked.chainId, argResponse.status);
                return;
            }
            const auto& body = argResponse.body;
            const auto status = body.value("status", std::string());
            if (status == "skipped") {
                const auto reason = body.value("reason", std::string());
                if (reason == "off" || reason == "director_off" || reason == "no_director_model") {
                    backoffUntil = ticks(Clock::now() + OFF_BACKOFF);
                }
                spdlog::debug("director_moment_skipped chain={} reason={}", argAsked.chainId, reason);
                return;
            }
            const auto moment = body.find("moment_id");
            const auto roster = body.find("roster");
            if (status != "scene" || moment == body.end() || !moment->is_string() || roster == body.end() || !roster->is_array() ||
                roster->empty() || roster->size() > MAX_ROSTER) {
                spdlog::warn("director_moment_answer_unreadable chain={}", argAsked.chainId);
                return;
            }
            Offer next;
            next.momentId = moment->get<std::string>();
            next.session = argAsked.session;
            next.connection = argAsked.connection;
            next.expires = Clock::now() + OFFER_LIFETIME;
            for (const auto& rid : *roster) {
                const auto found = rid.is_string() ? std::ranges::find_if(argAsked.roster, [&](const auto& argActor) {
                    return argActor.rid == rid.get<std::string>();
                }) : argAsked.roster.end();
                if (found == argAsked.roster.end() || std::ranges::any_of(next.cast, [&](const auto& argActor) { return argActor.rid == found->rid; })) {
                    spdlog::warn("director_moment_answer_unknown_actor chain={}", argAsked.chainId);
                    return;
                }
                next.cast.push_back(*found);
            }
            spdlog::info("director_moment_offered chain={} moment={} actors={}", argAsked.chainId, next.momentId, next.cast.size());
            std::lock_guard lock(offerMutex);
            offer = std::move(next);
        }

        // Game thread. Starts the offered scene once, if the same load and connection are still quiet.
        void playOffer(bool argIdle) {
            std::optional<Offer> taken;
            {
                std::lock_guard lock(offerMutex);
                taken.swap(offer);
            }
            if (!taken) {
                return;
            }
            if (Clock::now() >= taken->expires || !argIdle || !LoadEpoch::matches(taken->session) ||
                ServerSocket::get().connectionEpoch() != taken->connection) {
                spdlog::info("director_moment_offer_dropped moment={}", taken->momentId);
                return;
            }
            DirectorSceneRequest::sendMoment(taken->momentId, taken->cast, taken->session);
        }
    }

    void DirectorMoment::poll(bool argIdle) {
        if (!ActorCondition::onMainThread()) {
            return;
        }
        playOffer(argIdle);
        const auto now = Clock::now();
        if (!argIdle) {
            quietSince.reset();
            return;
        }
        if (!quietSince) {
            quietSince = now;
        }
        if (now - *quietSince < QUIET_TIME || now < nextMoment || inFlight.load() || ticks(now) < backoffUntil.load()) {
            return;
        }
        const auto capability = ServerHandshake::get().directorMomentGeneration();
        const auto epoch = LoadEpoch::ready();
        const auto session = epoch ? LoadEpoch::sessionOf(epoch) : std::nullopt;
        if (!capability || !session) {
            return;
        }
        nextMoment = now + INTERVAL;

        std::string skip;
        const auto speakers = DialogueRequests::directorMomentRoster(*session, MAX_ROSTER, skip);
        if (speakers.empty()) {
            spdlog::debug("director_moment_not_sent reason={}", skip.empty() ? "nobody_nearby" : skip.c_str());
            return;
        }
        Asked asked;
        asked.chainId = Uuid::random();
        asked.session = *session;
        asked.connection = ServerSocket::get().connectionEpoch();
        nlohmann::json roster = nlohmann::json::array();
        for (const auto& speaker : speakers) {
            const auto actor = speaker.handle.get();
            if (!actor) {
                continue;
            }
            DirectorSceneRequest::MomentActor row;
            row.formId = speaker.formId;
            row.nativeHandle = speaker.handle.native_handle();
            row.rid = ReferenceResolver::toRid(speaker.formId);
            row.characterId = speaker.characterId;
            const auto distance = std::clamp(static_cast<double>(speaker.distance), 0.0, 100000.0);
            roster.push_back({{"rid", row.rid}, {"character_id", row.characterId},
                {"distance", std::isfinite(distance) ? std::round(distance) : 0.0}, {"follower", actor->IsPlayerTeammate()}});
            asked.roster.push_back(std::move(row));
        }
        if (asked.roster.empty() || asked.connection == 0) {
            return;
        }
        nlohmann::json body = {{"type", REQUEST_TYPE}, {"playthrough_id", session->playthroughId}, {"session_id", session->sessionId},
            {"chain_id", asked.chainId}, {"gamets", SaveState::currentGamets()}, {"gametm", ContextEvents::currentGametm()},
            {"roster", std::move(roster)}};
        const auto canSend = [generation = *capability, connection = asked.connection, sent = *session]() {
            return ServerHandshake::get().directorMomentGeneration() == generation && ServerSocket::get().connectionEpoch() == connection &&
                LoadEpoch::matches(sent);
        };
        inFlight = true;
        const auto chain = asked.chainId;
        if (!ApiClient::get().post(REQUEST_PATH, std::move(body), [asked = std::move(asked)](const ApiResponse& argResponse) {
                onAnswer(asked, argResponse);
            }, session->localEpoch, canSend)) {
            inFlight = false;
            spdlog::debug("director_moment_not_queued chain={}", chain);
        }
    }
}

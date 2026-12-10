// NpcOverrides implementation. Entries carry the load epoch they began in, so a load ends them without a hook; the
// player's place is read on the game thread, at once when begin() runs there, else in a queued game task.

#include "features/extensions/NpcOverrides.h"

#include "core/LoadEpoch.h"
#include "features/references/ReferenceResolver.h"
#include "features/speech/MouthBusy.h"
#include "net/ApiClient.h"
#include "skyrim/ActorCondition.h"
#include "skyrim/GameTask.h"

#include <algorithm>
#include <charconv>

namespace chim {
    namespace {
        // A whole number from argText within [argMin, argMax], or nothing.
        std::optional<int> wholeNumber(const std::string& argText, int argMin, int argMax) {
            int        value = 0;
            const auto end = argText.data() + argText.size();
            const auto [last, error] = std::from_chars(argText.data(), end, value);
            if (argText.empty() || error != std::errc() || last != end || value < argMin || value > argMax) {
                return std::nullopt;
            }
            return value;
        }

        // True when argValue is allowed for argKey (server-api.md, "Overrides").
        bool validValue(const std::string& argKey, const std::string& argValue) {
            if (argKey == NpcOverrides::KEY_MUTE || argKey == NpcOverrides::KEY_BUSY) {
                return argValue == "true";
            }
            if (argKey == NpcOverrides::KEY_LISTEN_DISTANCE) {
                return wholeNumber(argValue, NpcOverrides::MIN_LISTEN_DISTANCE, NpcOverrides::MAX_LISTEN_DISTANCE).has_value();
            }
            if (argKey == NpcOverrides::KEY_COMMENT_COOLDOWN) {
                return wholeNumber(argValue, 0, NpcOverrides::MAX_COMMENT_COOLDOWN_SECONDS).has_value();
            }
            return false;
        }
    }

    NpcOverrides& NpcOverrides::get() {
        static NpcOverrides instance;
        return instance;
    }

    bool NpcOverrides::begin(std::uint32_t argActorId, const std::string& argKey, const std::string& argValue, const std::string& argScopeId,
        const char* argSource) {
        // Everything is checked before anything changes; the place is filled on the game thread.
        const auto refuse = [&](const char* argReason) {
            spdlog::warn("npc_override_refused source={} actor={:08X} key={} scope_id={} reason={}", argSource, argActorId, argKey.substr(0, 32),
                argScopeId.substr(0, MAX_SCOPE_ID_BYTES), argReason);
            return false;
        };
        if (argActorId == 0) {
            return refuse("actor");
        }
        if (argScopeId.empty() || argScopeId.size() > MAX_SCOPE_ID_BYTES) {
            return refuse("scope_id");
        }
        if (!validValue(argKey, argValue)) {
            return refuse("value");
        }
        const auto epoch = LoadEpoch::ready();
        if (!LoadEpoch::isReady(epoch)) {
            return refuse("load_not_ready");
        }
        const auto place = ActorCondition::onMainThread() ? playerPlace() : 0;
        std::uint64_t order = 0;
        {
            std::lock_guard lock(mutex);
            pruneStale();
            const auto same = std::find_if(entries.begin(), entries.end(), [&](const Entry& argEntry) {
                return argEntry.actorId == argActorId && argEntry.key == argKey && argEntry.scopeId == argScopeId;
            });
            if (same == entries.end() && entries.size() >= MAX_OVERRIDES) {
                return refuse("full");
            }
            order = nextOrder++;
            Entry entry{argActorId, argKey, argValue, argScopeId, epoch, place, order};
            if (same != entries.end()) {
                *same = std::move(entry);
            } else {
                entries.push_back(std::move(entry));
            }
        }
        spdlog::info("npc_override_begun source={} actor={:08X} key={} value={} scope_id={}", argSource, argActorId, argKey, argValue, argScopeId);
        if (place == 0) {
            GameTask::add(SKSE::GetTaskInterface(), [this, order]() {
                const auto now = playerPlace();
                std::lock_guard lock(mutex);
                for (auto& entry : entries) {
                    if (entry.order == order && entry.place == 0) {
                        entry.place = now;
                    }
                }
            });
        }
        reportActor(argActorId);
        return true;
    }

    bool NpcOverrides::end(const std::string& argScopeId, const char* argReason) {
        // Every actor that lost an override is reported once afterwards.
        std::vector<std::uint32_t> actors;
        {
            std::lock_guard lock(mutex);
            pruneStale();
            for (auto entry = entries.begin(); entry != entries.end();) {
                if (entry->scopeId == argScopeId) {
                    actors.push_back(entry->actorId);
                    entry = entries.erase(entry);
                } else {
                    ++entry;
                }
            }
        }
        if (actors.empty()) {
            return false;
        }
        spdlog::info("npc_override_ended scope_id={} reason={} overrides={}", argScopeId, argReason, actors.size());
        std::sort(actors.begin(), actors.end());
        actors.erase(std::unique(actors.begin(), actors.end()), actors.end());
        for (const auto actorId : actors) {
            reportActor(actorId);
        }
        return true;
    }

    bool NpcOverrides::isMuted(std::uint32_t argActorId) {
        std::lock_guard lock(mutex);
        pruneStale();
        return valueOf(argActorId, KEY_MUTE).has_value();
    }

    bool NpcOverrides::isBusy(std::uint32_t argActorId) {
        std::lock_guard lock(mutex);
        pruneStale();
        return valueOf(argActorId, KEY_BUSY).has_value();
    }

    float NpcOverrides::listenDistance(std::uint32_t argActorId, float argDefault) {
        // The value was checked when it began, so it parses.
        std::lock_guard lock(mutex);
        pruneStale();
        const auto value = valueOf(argActorId, KEY_LISTEN_DISTANCE);
        const auto parsed = value ? wholeNumber(*value, MIN_LISTEN_DISTANCE, MAX_LISTEN_DISTANCE) : std::nullopt;
        return parsed ? static_cast<float>(*parsed) : argDefault;
    }

    void NpcOverrides::onPlayerCellChanged() {
        // An entry whose place was not read yet takes the current place instead of ending.
        const auto place = playerPlace();
        if (place == 0) {
            return;
        }
        std::vector<std::string> scopes;
        {
            std::lock_guard lock(mutex);
            pruneStale();
            for (auto& entry : entries) {
                if (entry.place == 0) {
                    entry.place = place;
                } else if (entry.place != place && std::find(scopes.begin(), scopes.end(), entry.scopeId) == scopes.end()) {
                    scopes.push_back(entry.scopeId);
                }
            }
        }
        for (const auto& scope : scopes) {
            end(scope, "cell_change");
        }
    }

    void NpcOverrides::reportActor(std::uint32_t argActorId) {
        // The post carries the whole state, so the server only keeps the newest one. It is tied to the ready load
        // and its session: a load withdraws it, and the server drops flags of an older session.
        const auto epoch = LoadEpoch::ready();
        const auto session = LoadEpoch::sessionOf(epoch);
        if (argActorId == 0 || !session) {
            return;
        }
        const bool busy = MouthBusy::isBusy(argActorId);
        nlohmann::json body = {{"type", "extensions.actor_flags"}, {"playthrough_id", session->playthroughId}, {"session_id", session->sessionId},
            {"rid", ReferenceResolver::toRid(argActorId)}};
        bool anySet = busy;
        {
            std::lock_guard lock(mutex);
            pruneStale();
            if (flaggedEpoch != epoch) {
                flagged.clear();
                flaggedEpoch = epoch;
            }
            const auto mute = valueOf(argActorId, KEY_MUTE);
            const auto busyOverride = valueOf(argActorId, KEY_BUSY);
            const auto distance = valueOf(argActorId, KEY_LISTEN_DISTANCE);
            const auto cooldown = valueOf(argActorId, KEY_COMMENT_COOLDOWN);
            body["busy"] = busy || busyOverride.has_value();
            body["mute"] = mute.has_value();
            body["listen_distance"] = distance ? nlohmann::json(wholeNumber(*distance, MIN_LISTEN_DISTANCE, MAX_LISTEN_DISTANCE).value_or(0)) : nullptr;
            body["comment_cooldown"] = cooldown ? nlohmann::json(wholeNumber(*cooldown, 0, MAX_COMMENT_COOLDOWN_SECONDS).value_or(0)) : nullptr;
            anySet = anySet || mute || busyOverride || distance || cooldown;
            // A cleared actor the server never heard of is not posted.
            if (!anySet && flagged.erase(argActorId) == 0) {
                return;
            }
            if (anySet) {
                flagged.insert(argActorId);
            }
        }
        const bool queued = ApiClient::get().post(FLAGS_PATH, body, [](const ApiResponse& argResponse) {
            if (!argResponse.withdrawn && argResponse.status != 200) {
                spdlog::warn("npc_flags_failed status={} error={}", argResponse.status, argResponse.error);
            }
        }, epoch);
        if (!queued) {
            spdlog::warn("npc_flags_not_queued actor={:08X}", argActorId);
        }
    }

    void NpcOverrides::pruneStale() {
        std::erase_if(entries, [](const Entry& argEntry) { return !LoadEpoch::isReady(argEntry.epoch); });
    }

    std::optional<std::string> NpcOverrides::valueOf(std::uint32_t argActorId, const char* argKey) const {
        // Linear: at most MAX_OVERRIDES entries.
        const Entry* newest = nullptr;
        for (const auto& entry : entries) {
            if (entry.actorId == argActorId && entry.key == argKey && (!newest || entry.order > newest->order)) {
                newest = &entry;
            }
        }
        return newest ? std::optional(newest->value) : std::nullopt;
    }

    std::uint32_t NpcOverrides::playerPlace() {
        // The same rule as a Rechat exchange's place (DialogueResults): the interior cell, else the worldspace.
        auto*       player = RE::PlayerCharacter::GetSingleton();
        const auto* cell = player ? player->GetParentCell() : nullptr;
        if (!cell) {
            return 0;
        }
        const auto* world = cell->IsInteriorCell() ? nullptr : player->GetWorldspace();
        return world ? world->GetFormID() : cell->GetFormID();
    }
}

// MiniHUD capture normalization, state rules, JSON and de-duplication (see MiniHudModel.h).

#include "features/minihud/MiniHudModel.h"

#include "json_http.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace chim {
    namespace {
        // Distances are capped here before converting to metres, so the rounded value
        // always fits the unsigned metre field shown on the page.
        constexpr float MAX_SHOWN_DISTANCE_UNITS = 1.0e6f;

        // The shown state of one person: death outranks combat.
        const char* actorState(const NearbyActor& argActor) {
            if (argActor.dead) {
                return "dead";
            }
            return argActor.combat ? "combat" : "alive";
        }

        // Eight upper-case hex digits, so people with the same name stay distinguishable.
        std::string refText(std::uint32_t argRid) {
            char text[9] = {};
            std::snprintf(text, sizeof(text), "%08X", static_cast<unsigned>(argRid));
            return std::string(text);
        }
    }

    // Works on at most MAX_SCAN_CANDIDATES entries, so both sorts stay small. Sorting by form
    // ID first puts repeats next to each other with the nearest first, so unique() keeps the
    // nearest; the second sort gives the shown order, with the form ID as the tie-break so
    // equal distances never swap between captures.
    MiniHudSnapshot MiniHudModel::normalize(std::vector<NearbyActor> argCandidates, bool argScanLimited) {
        MiniHudSnapshot snapshot;
        snapshot.state = MiniHudCapture::READY;
        snapshot.scanLimited = argScanLimited;
        if (argCandidates.size() > MAX_SCAN_CANDIDATES) {
            argCandidates.resize(MAX_SCAN_CANDIDATES);
            snapshot.scanLimited = true;
        }
        std::vector<NearbyActor> actors;
        actors.reserve(argCandidates.size());
        for (auto& candidate : argCandidates) {
            if (candidate.rid == 0 || !std::isfinite(candidate.distance) || candidate.distance < 0.0f) {
                continue;
            }
            if (candidate.name.size() > MAX_NAME_BYTES) {
                candidate.name.clear();
            }
            actors.push_back(std::move(candidate));
        }
        std::sort(actors.begin(), actors.end(), [](const NearbyActor& argLeft, const NearbyActor& argRight) {
            if (argLeft.rid != argRight.rid) {
                return argLeft.rid < argRight.rid;
            }
            return argLeft.distance < argRight.distance;
        });
        const auto last = std::unique(actors.begin(), actors.end(), [](const NearbyActor& argLeft, const NearbyActor& argRight) {
            return argLeft.rid == argRight.rid;
        });
        actors.erase(last, actors.end());
        std::sort(actors.begin(), actors.end(), [](const NearbyActor& argLeft, const NearbyActor& argRight) {
            if (argLeft.distance != argRight.distance) {
                return argLeft.distance < argRight.distance;
            }
            return argLeft.rid < argRight.rid;
        });
        snapshot.found = actors.size();
        if (actors.size() > MAX_ENTRIES) {
            actors.resize(MAX_ENTRIES);
        }
        snapshot.actors = std::move(actors);
        return snapshot;
    }

    // Both fences must match; a snapshot that holds nothing is never current.
    bool MiniHudModel::isCurrent(const MiniHudSnapshot& argSnapshot, std::uint64_t argContextRevision, std::uint32_t argLoadGeneration) {
        return argSnapshot.state != MiniHudCapture::NONE && argSnapshot.contextRevision == argContextRevision &&
               argSnapshot.loadGeneration == argLoadGeneration;
    }

    // Hidden while switched off, unavailable, outside a ready game or under a blocking menu.
    // A snapshot that is not current shows only "cleared", so an earlier place or load never
    // appears as the present one. Otherwise the capture is shown as it was taken.
    MiniHudView MiniHudModel::derive(const MiniHudInputs& argInputs) {
        MiniHudView view;
        if (!argInputs.enabled || !argInputs.available || !argInputs.gameReady || argInputs.blockingMenu) {
            return view;
        }
        view.visible = true;
        const auto& snapshot = argInputs.snapshot;
        if (!isCurrent(snapshot, argInputs.contextRevision, argInputs.loadGeneration)) {
            view.state = "cleared";
            return view;
        }
        view.sequence = snapshot.sequence;
        if (snapshot.state == MiniHudCapture::UNAVAILABLE) {
            view.state = "unavailable";
            return view;
        }
        view.state = "ready";
        view.found = snapshot.found;
        view.scanLimited = snapshot.scanLimited;
        const auto shown = (std::min)(snapshot.actors.size(), MAX_ENTRIES);
        view.truncated = snapshot.found > shown;
        for (std::size_t index = 0; index < shown; ++index) {
            const auto& actor = snapshot.actors[index];
            MiniHudEntry entry;
            entry.name = actor.name.size() > MAX_NAME_BYTES ? std::string() : actor.name;
            entry.ref = refText(actor.rid);
            entry.meters = static_cast<std::uint32_t>(std::lround((std::min)(actor.distance, MAX_SHOWN_DISTANCE_UNITS) / UNITS_PER_METRE));
            entry.state = actorState(actor);
            view.entries.push_back(std::move(entry));
        }
        return view;
    }

    // dumpJson keeps invalid UTF-8 in a name from throwing.
    std::string MiniHudModel::renderJson(const MiniHudView& argView) {
        nlohmann::json entries = nlohmann::json::array();
        for (const auto& entry : argView.entries) {
            entries.push_back({
                { "name", entry.name },
                { "ref", entry.ref },
                { "meters", entry.meters },
                { "state", entry.state },
            });
        }
        return dumpJson({
            { "revision", argView.revision },
            { "visible", argView.visible },
            { "state", argView.state },
            { "sequence", argView.sequence },
            { "entries", entries },
            { "found", argView.found },
            { "truncated", argView.truncated },
            { "scanLimited", argView.scanLimited },
        });
    }

    // Compares every shown field; the revision is not compared.
    bool MiniHudModel::changed(const MiniHudView& argView) const {
        if (!memberHasLast || memberLast.visible != argView.visible || memberLast.state != argView.state ||
            memberLast.sequence != argView.sequence || memberLast.found != argView.found || memberLast.truncated != argView.truncated ||
            memberLast.scanLimited != argView.scanLimited || memberLast.entries.size() != argView.entries.size()) {
            return true;
        }
        for (std::size_t index = 0; index < argView.entries.size(); ++index) {
            const auto& left = memberLast.entries[index];
            const auto& right = argView.entries[index];
            if (left.name != right.name || left.ref != right.ref || left.meters != right.meters || left.state != right.state) {
                return true;
            }
        }
        return false;
    }

    // Bounded to the JavaScript-safe integer range.
    std::uint64_t MiniHudModel::takeRevision() {
        memberRevision = (std::min)(memberRevision + 1, MAX_TOKEN);
        return memberRevision;
    }

    // The "has last" flag is cleared during the copy and set only after it, so a copy that
    // fails part-way leaves no snapshot to skip against.
    void MiniHudModel::commit(const MiniHudView& argView) {
        memberHasLast = false;
        memberLast = argView;
        memberHasLast = true;
    }
}

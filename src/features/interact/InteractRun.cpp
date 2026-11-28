// Interact composition checks. See InteractRun.h.

#include "features/interact/InteractRun.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <utility>

namespace chim {
    namespace {
        // The furthest expiry that can be admitted. Stored windows are tightened to the step count, not to this whole TTL.
        // Both stay under an hour so a later duration cast cannot overflow.
        constexpr auto PROTOCOL_TTL = std::chrono::seconds{InteractRun::MAX_STEPS * InteractRun::DEADLINE_SECONDS};
        constexpr auto EXPIRY_HORIZON = PROTOCOL_TTL + InteractRun::EXPIRY_CLOCK_MARGIN;
        static_assert(PROTOCOL_TTL > InteractRun::RECEIPT_SUBMISSION_RESERVE, "the protocol TTL still leaves time after the receipt reserve");
        static_assert(EXPIRY_HORIZON > PROTOCOL_TTL, "the admission horizon is wider than the stored window");
        static_assert(EXPIRY_HORIZON < std::chrono::hours{1}, "the clock margin stays inside one hour");
        static_assert(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::duration::max()) >= EXPIRY_HORIZON,
            "an admitted expiry still fits in a steady-clock duration");

        // Restore amounts keep the donor's fractional magnitudes. Indexes and revisions stay integers.
        std::optional<double> magnitude(const nlohmann::json& argValue) {
            if (!argValue.is_number()) {
                return std::nullopt;
            }
            const double value = argValue.get<double>();
            if (!std::isfinite(value) || value < InteractRun::MIN_VALUE || value > InteractRun::MAX_VALUE) {
                return std::nullopt;
            }
            return value;
        }
        struct EffectSpec {
            const char* name;
            const char* actorValue;
        };

        constexpr EffectSpec EFFECTS[] = {
            {"heal", "health"},
            {"restore_stamina", "stamina"},
            {"restore_magicka", "magicka"},
        };

        // True when argSegment is a lowercase composition id part.
        bool validSegment(std::string_view argSegment) {
            if (argSegment.empty() || argSegment.size() > 31 || argSegment[0] < 'a' || argSegment[0] > 'z') {
                return false;
            }
            return std::all_of(argSegment.begin(), argSegment.end(), [](char argCharacter) {
                return (argCharacter >= 'a' && argCharacter <= 'z') || (argCharacter >= '0' && argCharacter <= '9') || argCharacter == '_';
            });
        }

        // namespace:name. The chim namespace is allowed for server-authored compositions.
        bool compositionIdOk(std::string_view argId) {
            const auto colon = argId.find(':');
            if (colon == std::string_view::npos || argId.find(':', colon + 1) != std::string_view::npos) {
                return false;
            }
            return validSegment(argId.substr(0, colon)) && validSegment(argId.substr(colon + 1));
        }

        // Eight uppercase hexadecimal digits, the same shape as a runtime rid.
        bool hexRid(std::string_view argText) {
            if (argText.size() != 8) {
                return false;
            }
            return std::all_of(argText.begin(), argText.end(), [](unsigned char argCharacter) {
                return (argCharacter >= '0' && argCharacter <= '9') || (argCharacter >= 'A' && argCharacter <= 'F');
            });
        }

        // True when argObject has exactly these keys and no others.
        bool exactKeys(const nlohmann::json& argObject, std::initializer_list<const char*> argKeys) {
            if (!argObject.is_object() || argObject.size() != argKeys.size()) {
                return false;
            }
            return std::all_of(argKeys.begin(), argKeys.end(), [&](const char* argKey) { return argObject.contains(argKey); });
        }

        // A JSON integer in the inclusive range, or nothing.
        std::optional<std::int64_t> rangedInt(const nlohmann::json& argValue, std::int64_t argMin, std::int64_t argMax) {
            if (!argValue.is_number_integer()) {
                return std::nullopt;
            }
            const auto value = argValue.get<std::int64_t>();
            if (value < argMin || value > argMax) {
                return std::nullopt;
            }
            return value;
        }

        const EffectSpec* effectSpec(std::string_view argEffect) {
            for (const auto& spec : EFFECTS) {
                if (argEffect == spec.name) {
                    return &spec;
                }
            }
            return nullptr;
        }

        // A short label the list may show. Control bytes are refused.
        bool labelOk(std::string_view argLabel) {
            if (argLabel.empty() || argLabel.size() > 240) {
                return false;
            }
            return std::all_of(argLabel.begin(), argLabel.end(), [](unsigned char argCharacter) {
                return argCharacter >= 0x20 && argCharacter != 0x7F;
            });
        }

        // Cache identity for the list. A string or a positive integer is kept. Anything else is refused.
        std::optional<std::string> revSetText(const nlohmann::json& argValue) {
            if (argValue.is_string()) {
                const auto text = argValue.get<std::string>();
                if (text.empty() || text.size() > 128) {
                    return std::nullopt;
                }
                const bool plain = std::all_of(text.begin(), text.end(), [](unsigned char argCharacter) {
                    return argCharacter >= 0x20 && argCharacter != 0x7F;
                });
                return plain ? std::optional<std::string>(text) : std::nullopt;
            }
            const auto number = rangedInt(argValue, 1, InteractRun::MAX_REVISION);
            if (!number) {
                return std::nullopt;
            }
            return std::to_string(*number);
        }

        bool reasonIs(const char* argReason, std::initializer_list<const char*> argAllowed) {
            if (!argReason || argReason[0] == '\0') {
                return false;
            }
            return std::any_of(argAllowed.begin(), argAllowed.end(), [&](const char* argCandidate) { return std::string_view(argReason) == argCandidate; });
        }

        bool earlierUncertain(const std::vector<InteractRun::Record>& argDone) {
            return std::any_of(argDone.begin(), argDone.end(), [](const InteractRun::Record& argRecord) {
                return argRecord.outcome == InteractRun::Outcome::Expired || argRecord.outcome == InteractRun::Outcome::Unknown;
            });
        }

        bool dependenciesApplied(const InteractRun::Step& argStep, const std::vector<InteractRun::Record>& argDone) {
            for (const int dependency : argStep.dependencies) {
                if (dependency < 0 || static_cast<std::size_t>(dependency) >= argDone.size()) {
                    return false;
                }
                if (argDone[static_cast<std::size_t>(dependency)].outcome != InteractRun::Outcome::Applied) {
                    return false;
                }
            }
            return true;
        }

        // True when the recorded rows are exactly the plan, in order, with reasons this client sends.
        bool recordsMatchPlan(const std::vector<InteractRun::Step>& argPlan, const std::vector<InteractRun::Record>& argRecords) {
            if (argPlan.empty() || argPlan.size() != argRecords.size() || argPlan.size() > InteractRun::MAX_STEPS) {
                return false;
            }
            bool uncertain = false;
            for (std::size_t index = 0; index < argPlan.size(); ++index) {
                const auto& step = argPlan[index];
                const auto& record = argRecords[index];
                if (record.index != step.index || record.effect != step.effect || step.index != static_cast<int>(index)) {
                    return false;
                }
                if (uncertain && record.outcome != InteractRun::Outcome::Skipped) {
                    return false;
                }
                if (record.outcome == InteractRun::Outcome::Applied) {
                    if (record.reason != nullptr || !record.observed || !InteractRun::witnessAccepts(step, *record.observed)) {
                        return false;
                    }
                } else if (record.outcome == InteractRun::Outcome::Refused) {
                    if (record.observed || !reasonIs(record.reason,
                                              {InteractRun::REASON_ALREADY_FULL, InteractRun::REASON_TARGET_CHANGED, InteractRun::REASON_TARGET_DEAD,
                                                  InteractRun::REASON_OUT_OF_REACH, InteractRun::REASON_TARGET_UNAVAILABLE})) {
                        return false;
                    }
                } else if (record.outcome == InteractRun::Outcome::Failed) {
                    if (record.observed || !reasonIs(record.reason, {InteractRun::REASON_NO_CHANGE})) {
                        return false;
                    }
                } else if (record.outcome == InteractRun::Outcome::Expired) {
                    if (record.observed || !reasonIs(record.reason, {InteractRun::REASON_DEADLINE})) {
                        return false;
                    }
                    uncertain = true;
                } else if (record.outcome == InteractRun::Outcome::Unknown) {
                    if (record.observed || !reasonIs(record.reason, {InteractRun::REASON_UNWITNESSED, InteractRun::REASON_UNBOUNDED, InteractRun::REASON_INTERRUPTED})) {
                        return false;
                    }
                    uncertain = true;
                } else if (record.outcome == InteractRun::Outcome::Skipped) {
                    if (record.observed || !reasonIs(record.reason, {InteractRun::REASON_DEPENDENCY, InteractRun::REASON_FOLLOWS_UNCERTAIN})) {
                        return false;
                    }
                } else {
                    return false;
                }
            }
            return true;
        }
    }

    bool InteractRun::capabilityOn(const nlohmann::json& argCapabilities) {
        // A missing field, a number, or the string "true" leaves the feature off.
        if (!argCapabilities.is_object()) {
            return false;
        }
        const auto found = argCapabilities.find(CAPABILITY);
        return found != argCapabilities.end() && found->is_boolean() && found->get<bool>();
    }

    nlohmann::json InteractRun::supportedEffects() {
        // Version 1 is a JSON integer. A boolean true is not this field.
        nlohmann::json effects = nlohmann::json::array();
        for (const auto& spec : EFFECTS) {
            effects.push_back({{"name", spec.name}, {"v", 1}});
        }
        return effects;
    }

    bool InteractRun::sameBinding(const Binding& argOrigin, const Binding& argNow) {
        // Every field is part of the run. The form id and handle stay local; the wire names the target by target_rid.
        // A blank request or a zero handle is not a match.
        if (argOrigin.connection == 0 || argOrigin.loadEpoch == 0 || argOrigin.targetFormId == 0 || argOrigin.targetHandle == 0 ||
            argOrigin.compositionRev == 0) {
            return false;
        }
        return argOrigin.connection == argNow.connection && argOrigin.loadEpoch == argNow.loadEpoch &&
            argOrigin.playthroughId == argNow.playthroughId && argOrigin.sessionId == argNow.sessionId &&
            argOrigin.requestId == argNow.requestId && argOrigin.targetRid == argNow.targetRid && argOrigin.targetFormId == argNow.targetFormId &&
            argOrigin.targetHandle == argNow.targetHandle && argOrigin.compositionId == argNow.compositionId &&
            argOrigin.compositionRev == argNow.compositionRev && Uuid::isValid(argOrigin.playthroughId) && Uuid::isValid(argOrigin.sessionId) &&
            Uuid::isValid(argOrigin.requestId) && hexRid(argOrigin.targetRid) && compositionIdOk(argOrigin.compositionId);
    }

    const char* InteractRun::actorValueName(std::string_view argEffect) {
        // The three registered restores. Any other name, including a known donor effect, has no value here.
        const auto* spec = effectSpec(argEffect);
        return spec ? spec->actorValue : nullptr;
    }

    bool InteractRun::witnessAccepts(const Step& argStep, const Witness& argWitness) {
        // The increase has to be the literal actor value, finite, and no larger than the step asked for.
        const char* actorValue = actorValueName(argStep.effect);
        if (!actorValue || argWitness.av != actorValue || !std::isfinite(argWitness.before) || !std::isfinite(argWitness.after)) {
            return false;
        }
        if (!(argWitness.after > argWitness.before)) {
            return false;
        }
        return argWitness.after - argWitness.before <= static_cast<double>(argStep.value) + WITNESS_SLACK;
    }

    std::optional<std::vector<InteractRun::Step>> InteractRun::parseSteps(const nlohmann::json& argSteps) {
        // The plan is checked on its own: count, order, known effects, finite magnitudes, living targets and earlier dependencies.
        if (!argSteps.is_array() || argSteps.empty() || argSteps.size() > MAX_STEPS) {
            return std::nullopt;
        }
        std::vector<Step> steps;
        steps.reserve(argSteps.size());
        for (std::size_t index = 0; index < argSteps.size(); ++index) {
            const auto& row = argSteps[index];
            if (!exactKeys(row, {"index", "effect", "value", "requires", "alive"})) {
                return std::nullopt;
            }
            const auto stepIndex = rangedInt(row["index"], 0, MAX_STEPS - 1);
            const auto value = magnitude(row["value"]);
            if (!stepIndex || *stepIndex != static_cast<std::int64_t>(index) || !value || !row["effect"].is_string() || !row["alive"].is_boolean() ||
                !row["alive"].get<bool>() || !row["requires"].is_array()) {
                return std::nullopt;
            }
            const auto effect = row["effect"].get<std::string>();
            if (!effectSpec(effect)) {
                return std::nullopt;
            }
            Step step;
            step.index = static_cast<int>(*stepIndex);
            step.effect = effect;
            step.value = *value;
            step.alive = true;
            for (const auto& dependency : row["requires"]) {
                const auto earlier = rangedInt(dependency, 0, static_cast<std::int64_t>(index) - 1);
                if (!earlier || std::find(step.dependencies.begin(), step.dependencies.end(), static_cast<int>(*earlier)) != step.dependencies.end()) {
                    return std::nullopt;
                }
                step.dependencies.push_back(static_cast<int>(*earlier));
            }
            steps.push_back(std::move(step));
        }
        return steps;
    }

    std::optional<InteractRun::Catalog> InteractRun::parseCatalog(const nlohmann::json& argBody) {
        // rev_set identifies the list. One composition that fails its own checks is skipped.
        if (!argBody.is_object() || !argBody.contains("rev_set") || !argBody.contains("compositions") || !argBody["compositions"].is_array()) {
            return std::nullopt;
        }
        const auto revSet = revSetText(argBody["rev_set"]);
        if (!revSet) {
            return std::nullopt;
        }
        Catalog catalog;
        catalog.revSet = *revSet;
        for (const auto& row : argBody["compositions"]) {
            if (!exactKeys(row, {"id", "rev", "label", "target", "steps"}) || !row["id"].is_string() || !row["label"].is_string() ||
                !row["target"].is_string() || !row["steps"].is_array()) {
                continue;
            }
            const auto revision = rangedInt(row["rev"], 1, MAX_REVISION);
            const auto id = row["id"].get<std::string>();
            const auto label = row["label"].get<std::string>();
            if (!revision || !compositionIdOk(id) || !labelOk(label) || row["target"].get<std::string>() != "living" || row["steps"].empty() ||
                row["steps"].size() > MAX_STEPS) {
                continue;
            }
            ListedComposition composition;
            composition.id = id;
            composition.revision = static_cast<std::uint64_t>(*revision);
            composition.label = label;
            composition.target = "living";
            bool stepsOk = true;
            for (const auto& stepRow : row["steps"]) {
                if (!exactKeys(stepRow, {"effect", "value"}) || !stepRow["effect"].is_string()) {
                    stepsOk = false;
                    break;
                }
                const auto value = magnitude(stepRow["value"]);
                const auto effect = stepRow["effect"].get<std::string>();
                if (!value || !effectSpec(effect)) {
                    stepsOk = false;
                    break;
                }
                composition.steps.push_back(ListedStep{effect, *value});
            }
            if (stepsOk) {
                catalog.compositions.push_back(std::move(composition));
            }
        }
        return catalog;
    }

    std::optional<InteractRun::Admission> InteractRun::parseAdmission(const nlohmann::json& argBody) {
        // The run id and the steps are required. Extra envelope fields are ignored. A bad step rejects the run.
        if (!argBody.is_object() || !argBody.contains("run_id") || !argBody.contains("steps") || !argBody.contains("deadline_s") ||
            !argBody.contains("expires_at")) {
            return std::nullopt;
        }
        if (!argBody["run_id"].is_string() || !argBody["expires_at"].is_string()) {
            return std::nullopt;
        }
        const auto runId = argBody["run_id"].get<std::string>();
        const auto expiresAt = argBody["expires_at"].get<std::string>();
        const auto deadline = rangedInt(argBody["deadline_s"], DEADLINE_SECONDS, DEADLINE_SECONDS);
        const auto steps = parseSteps(argBody["steps"]);
        if (!Uuid::isValid(runId) || !deadline || !InteractRun::expiresAt(expiresAt) || !steps) {
            return std::nullopt;
        }
        return Admission{runId, expiresAt, *steps};
    }

    bool InteractRun::sameOffer(const std::vector<ListedStep>& argOffer, const std::vector<Step>& argPlan) {
        // The list row is the recipe the player chose. The plan may be scheduled only when it is that recipe.
        // Magnitudes compare exactly. Witness slack does not make a nearby amount the same.
        if (argOffer.empty() || argOffer.size() != argPlan.size() || argOffer.size() > static_cast<std::size_t>(MAX_STEPS)) {
            return false;
        }
        for (std::size_t index = 0; index < argOffer.size(); ++index) {
            if (argPlan[index].effect != argOffer[index].effect || argPlan[index].value != argOffer[index].value) {
                return false;
            }
        }
        return true;
    }

    nlohmann::json InteractRun::runRequest(const Binding& argBinding) {
        // target_rid is the target on the wire. The captured form id and handle stay on the binding and are not sent.
        return nlohmann::json{{"composition_id", argBinding.compositionId}, {"rev", argBinding.compositionRev},
            {"playthrough_id", argBinding.playthroughId}, {"session_id", argBinding.sessionId}, {"request_id", argBinding.requestId},
            {"target_rid", argBinding.targetRid}, {"target_kind", "living"}, {"effects_supported", supportedEffects()}};
    }

    const char* InteractRun::outcomeWire(Outcome argOutcome) {
        // Composition words only. succeeded belongs to a plugin handler and is not one of these.
        switch (argOutcome) {
            case Outcome::Applied:
                return "applied";
            case Outcome::Refused:
                return "refused";
            case Outcome::Failed:
                return "failed";
            case Outcome::Expired:
                return "expired";
            case Outcome::Skipped:
                return "skipped";
            case Outcome::Unknown:
                return "unknown";
        }
        return nullptr;
    }

    bool InteractRun::isPluginCompletion(const nlohmann::json& argObject) {
        // A player or dialogue completion carries source and no effect list. It is never posted as a composition receipt.
        if (!argObject.is_object() || !argObject.contains("source") || !argObject.contains("outcome") || argObject.contains("effect") ||
            argObject.contains("steps")) {
            return false;
        }
        if (!argObject["source"].is_string() || !argObject["outcome"].is_string()) {
            return false;
        }
        const auto source = argObject["source"].get<std::string>();
        return source == "plugin" || source == "native" || source == "plugin_reported";
    }

    InteractRun::Sequence::Sequence(std::vector<Step> argSteps) : plan(std::move(argSteps)), deadlines(plan.size()) {
        // A plan that is empty or longer than the limit is stored as empty so nothing runs.
        if (plan.empty() || plan.size() > MAX_STEPS) {
            plan.clear();
            deadlines.clear();
        }
    }

    bool InteractRun::Sequence::cap(std::chrono::steady_clock::time_point argCutoff) {
        // The first cutoff stays. Moving it later would extend the server expiry.
        if (absoluteCutoff) {
            return false;
        }
        absoluteCutoff = argCutoff;
        return true;
    }

    void InteractRun::Sequence::arm(std::chrono::steady_clock::time_point argDeadline) {
        // The first deadline stays. Extending it would give an uncertain step another chance.
        // The absolute cutoff is the latest instant a step may be given, even when argDeadline is a fresh 15 seconds.
        if (done.size() >= plan.size() || deadlines[done.size()]) {
            return;
        }
        auto deadline = argDeadline;
        if (absoluteCutoff && deadline > *absoluteCutoff) {
            deadline = *absoluteCutoff;
        }
        deadlines[done.size()] = deadline;
    }

    InteractRun::Sequence::Next InteractRun::Sequence::next(std::chrono::steady_clock::time_point argNow) const {
        // Skip before the deadline so an uncertain or unmet dependency is not executed and then expired.
        Next decision;
        if (done.size() >= plan.size()) {
            decision.action = Next::Action::Finished;
            return decision;
        }
        decision.index = static_cast<int>(done.size());
        if (earlierUncertain(done)) {
            decision.action = Next::Action::Skip;
            decision.reason = REASON_FOLLOWS_UNCERTAIN;
            return decision;
        }
        if (!dependenciesApplied(plan[done.size()], done)) {
            decision.action = Next::Action::Skip;
            decision.reason = REASON_DEPENDENCY;
            return decision;
        }
        // The shared cutoff wins over a per-step budget. A step is not executed after it.
        if (absoluteCutoff && argNow > *absoluteCutoff) {
            decision.action = Next::Action::Expire;
            decision.reason = REASON_DEADLINE;
            return decision;
        }
        if (deadlines[done.size()] && argNow > *deadlines[done.size()]) {
            decision.action = Next::Action::Expire;
            decision.reason = REASON_DEADLINE;
            return decision;
        }
        decision.action = Next::Action::Execute;
        return decision;
    }

    bool InteractRun::Sequence::settle(std::chrono::steady_clock::time_point argNow, const Next& argSeen, Outcome argOutcome, const char* argReason,
        std::optional<Witness> argObserved) {
        // The seen decision has to still be the next step. A repeat, or a different action, records nothing.
        const auto expected = next(argNow);
        if (expected.action == Next::Action::Finished || expected.action != argSeen.action || expected.index != argSeen.index ||
            std::string_view(expected.reason ? expected.reason : "") != (argSeen.reason ? argSeen.reason : "")) {
            return false;
        }
        Record record;
        record.index = plan[done.size()].index;
        record.effect = plan[done.size()].effect;
        if (expected.action == Next::Action::Skip) {
            record.outcome = Outcome::Skipped;
            record.reason = expected.reason;
        } else if (expected.action == Next::Action::Expire) {
            record.outcome = Outcome::Expired;
            record.reason = REASON_DEADLINE;
        } else if (expected.action == Next::Action::Execute && argOutcome != Outcome::Skipped && argOutcome != Outcome::Expired) {
            record.outcome = argOutcome;
            record.reason = argReason;
            record.observed = std::move(argObserved);
            if (record.outcome == Outcome::Applied && (!record.observed || !witnessAccepts(plan[done.size()], *record.observed))) {
                // The restore already happened once. An unacceptable reading is uncertain and is not restored again.
                record.outcome = Outcome::Unknown;
                record.reason = REASON_UNWITNESSED;
                record.observed.reset();
            }
        } else {
            return false;
        }
        done.push_back(std::move(record));
        return true;
    }

    bool InteractRun::Sequence::complete() const {
        // Every accepted step has one record. An empty plan is not a finished run.
        return !plan.empty() && done.size() == plan.size();
    }

    bool InteractRun::Sequence::interrupt(std::chrono::steady_clock::time_point argNow) {
        // Closes the plan without a restore. Steps already recorded, including their witnesses, stay as they are.
        if (plan.empty()) {
            return false;
        }
        while (done.size() < plan.size()) {
            const auto decision = next(argNow);
            if (decision.action == Next::Action::Finished) {
                break;
            }
            const bool recorded = decision.action == Next::Action::Execute
                ? settle(argNow, decision, Outcome::Unknown, REASON_INTERRUPTED, std::nullopt)
                : settle(argNow, decision, decision.action == Next::Action::Expire ? Outcome::Expired : Outcome::Skipped, decision.reason, std::nullopt);
            if (!recorded) {
                return false;
            }
        }
        return complete();
    }

    std::optional<std::chrono::system_clock::time_point> InteractRun::expiresAt(std::string_view argText) {
        // Civil UTC to a system_clock instant. The server writes this exact second form and no fractions.
        if (argText.size() != 20 || argText[4] != '-' || argText[7] != '-' || argText[10] != 'T' || argText[13] != ':' || argText[16] != ':' ||
            argText[19] != 'Z') {
            return std::nullopt;
        }
        auto number = [](std::string_view argPart, int& argOut) {
            if (argPart.empty()) {
                return false;
            }
            int value = 0;
            for (const char character : argPart) {
                if (character < '0' || character > '9') {
                    return false;
                }
                value = value * 10 + (character - '0');
            }
            argOut = value;
            return true;
        };
        int year = 0;
        int month = 0;
        int day = 0;
        int hour = 0;
        int minute = 0;
        int second = 0;
        if (!number(argText.substr(0, 4), year) || !number(argText.substr(5, 2), month) || !number(argText.substr(8, 2), day) ||
            !number(argText.substr(11, 2), hour) || !number(argText.substr(14, 2), minute) || !number(argText.substr(17, 2), second)) {
            return std::nullopt;
        }
        if (year < 1970 || year > 9999 || month < 1 || month > 12 || hour > 23 || minute > 59 || second > 59) {
            return std::nullopt;
        }
        static constexpr int DAYS_IN_MONTH[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        const int daysInMonth = DAYS_IN_MONTH[month] + (month == 2 && leap ? 1 : 0);
        if (day < 1 || day > daysInMonth) {
            return std::nullopt;
        }
        const int shiftedYear = year - (month <= 2 ? 1 : 0);
        const int era = (shiftedYear >= 0 ? shiftedYear : shiftedYear - 399) / 400;
        const unsigned yearOfEra = static_cast<unsigned>(shiftedYear - era * 400);
        const unsigned dayOfYear = (153 * (static_cast<unsigned>(month) + (month > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(day) - 1;
        const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
        const auto days = static_cast<std::int64_t>(era) * 146097 + static_cast<std::int64_t>(dayOfEra) - 719468;
        const auto seconds = days * 86400 + static_cast<std::int64_t>(hour) * 3600 + static_cast<std::int64_t>(minute) * 60 + second;
        // The time_point constructor converts seconds into native ticks. Reject a count that conversion cannot hold.
        static_assert(std::chrono::system_clock::period::num == 1, "system_clock seconds are an integer number of native ticks");
        constexpr auto maxSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::duration::max()).count();
        if (seconds < 0 || seconds > maxSeconds) {
            return std::nullopt;
        }
        return std::chrono::system_clock::time_point{std::chrono::seconds{seconds}};
    }

    InteractRun::CatalogDisposition InteractRun::classifyCatalog(const CatalogReport& argReport) {
        // Another generation's callback must not clear the fetch that a newer request stored, or be logged as its refusal.
        if (argReport.callbackGeneration == 0 || argReport.callbackGeneration != argReport.liveGeneration) {
            return CatalogDisposition::Ignore;
        }
        if (!argReport.success) {
            return argReport.fetchGeneration == argReport.callbackGeneration ? CatalogDisposition::Refuse : CatalogDisposition::Ignore;
        }
        // The list itself is proof for this connection. A token left at zero was cleared by a stale callback.
        if (argReport.fetchGeneration == argReport.callbackGeneration || argReport.fetchGeneration == 0) {
            return CatalogDisposition::Keep;
        }
        return CatalogDisposition::Ignore;
    }

    bool InteractRun::catalogIsCurrent(std::uint64_t argCatalogGeneration, std::uint64_t argLiveGeneration, bool argReady) {
        // The chooser reads this before begin(). Rows from the previous connection must not appear in between.
        return argReady && argCatalogGeneration != 0 && argCatalogGeneration == argLiveGeneration;
    }

    InteractRun::CatalogRepair InteractRun::catalogRepair(int argStatus, bool argWithdrawn, bool argOwnsLoad, bool argOwnsConnection,
        const nlohmann::json& argBody) {
        // The run was refused before any effect. Only these three catalog codes ask for the list again.
        if (argWithdrawn || argStatus != 409 || !argOwnsLoad || !argOwnsConnection || !argBody.is_object() || argBody.size() != 1 ||
            !argBody.contains("error") || !argBody["error"].is_string()) {
            return CatalogRepair::None;
        }
        const auto error = argBody["error"].get<std::string>();
        if (error == "stale_rev" || error == "unknown_composition" || error == "target_kind_mismatch") {
            return CatalogRepair::Refetch;
        }
        return CatalogRepair::None;
    }

    InteractRun::CatalogOpenRefresh InteractRun::refreshOnOpen(const CatalogOpen& argOpen) {
        // One posted fetch is enough. A later read waits for it instead of queuing another.
        if (!argOpen.offered || argOpen.liveGeneration == 0 || argOpen.fetchOutstanding) {
            return CatalogOpenRefresh::None;
        }
        return CatalogOpenRefresh::Refetch;
    }

    bool InteractRun::admissionCurrent(std::chrono::steady_clock::time_point argDeadline, std::chrono::steady_clock::time_point argNow) {
        // The instant of the deadline is still the open run. The next moment is too late to apply its effects.
        return argNow <= argDeadline;
    }

    std::optional<std::chrono::steady_clock::time_point> InteractRun::receiptDeadline(std::chrono::system_clock::time_point argExpiresAt,
        std::chrono::system_clock::time_point argWall, std::chrono::steady_clock::time_point argSteady, int argStepCount,
        std::optional<std::chrono::steady_clock::time_point> argRequestStarted) {
        // The plan length is part of the protocol budget. An empty or oversized plan is not given a window.
        if (argStepCount < 1 || argStepCount > MAX_STEPS) {
            return std::nullopt;
        }
        // The server expiry is already past. The admission is stale, so the wait is not extended.
        if (argExpiresAt < argWall) {
            return std::nullopt;
        }
        // Whole seconds, rounded down, and the leftover ticks. The horizon is added only when that sum cannot wrap.
        const auto expiresFloored = std::chrono::floor<std::chrono::seconds>(argExpiresAt);
        const auto wallFloored = std::chrono::floor<std::chrono::seconds>(argWall);
        const auto expiresWide = static_cast<std::int64_t>(expiresFloored.time_since_epoch().count());
        const auto wallWide = static_cast<std::int64_t>(wallFloored.time_since_epoch().count());
        const auto horizonWide = static_cast<std::int64_t>(EXPIRY_HORIZON.count());
        const auto expiresFraction = argExpiresAt - expiresFloored;
        const auto wallFraction = argWall - wallFloored;
        if (wallWide <= std::numeric_limits<std::int64_t>::max() - horizonWide &&
            (expiresWide > wallWide + horizonWide || (expiresWide == wallWide + horizonWide && expiresFraction > wallFraction))) {
            return std::nullopt;
        }
        // The gap is inside the admission horizon, so this difference fits in a steady-clock duration.
        // The stored wait then stops at the validated step count times the per-step TTL. The clock margin is not added to it.
        auto remaining = std::chrono::duration_cast<std::chrono::steady_clock::duration>(argExpiresAt - argWall);
        const auto budget = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::seconds{argStepCount * DEADLINE_SECONDS});
        // A start after this sample is not a request start. The budget is then measured from the sample itself.
        if (argRequestStarted && *argRequestStarted <= argSteady) {
            const auto elapsed = argSteady - *argRequestStarted;
            if (elapsed >= budget) {
                return std::nullopt;
            }
            const auto fromStart = budget - elapsed;
            if (remaining > fromStart) {
                remaining = fromStart;
            }
        } else if (remaining > budget) {
            remaining = budget;
        }
        return argSteady + remaining;
    }

    std::optional<std::chrono::steady_clock::time_point> InteractRun::executionCutoff(std::chrono::system_clock::time_point argExpiresAt,
        std::chrono::system_clock::time_point argWall, std::chrono::steady_clock::time_point argSteady, int argStepCount,
        std::optional<std::chrono::steady_clock::time_point> argRequestStarted) {
        // Effects stop one reserve before the receipt deadline. That deadline is already capped at the step budget.
        const auto deadline = receiptDeadline(argExpiresAt, argWall, argSteady, argStepCount, argRequestStarted);
        if (!deadline) {
            return std::nullopt;
        }
        const auto remaining = *deadline - argSteady;
        const auto reserve = std::chrono::duration_cast<std::chrono::steady_clock::duration>(RECEIPT_SUBMISSION_RESERVE);
        // The reserve stays for sealing and posting. An effect is not given that time, including at the expiry instant.
        if (remaining <= reserve) {
            return argSteady - std::chrono::steady_clock::duration{1};
        }
        return *deadline - reserve;
    }

    bool InteractRun::refundWithdrawnAttempt(const ReceiptReport& argReport) {
        // The post was withdrawn before it was written. Only the send that was counted can be given back.
        return argReport.withdrawn && argReport.currentSend && argReport.sameLoad;
    }

    InteractRun::WithdrawnReceiptAction InteractRun::replayWithdrawnReceipt(const WithdrawnReceipt& argReceipt) {
        // The body was not written. Another generation, or a run gate that has already caught the live gate,
        // may post that same body. Leaving the gate and generation unchanged is what stops a withdrawal loop.
        if (!argReceipt.sameLoad || !argReceipt.currentSend) {
            return WithdrawnReceiptAction::Keep;
        }
        if (argReceipt.generationMoved || (argReceipt.gateMoved && argReceipt.gateIsLive)) {
            return WithdrawnReceiptAction::Resend;
        }
        return WithdrawnReceiptAction::Keep;
    }

    std::optional<std::chrono::seconds> InteractRun::healthRecheckDelay(int argArmed) {
        // argArmed counts probes already queued for this sealed receipt. The next delay does not depend on
        // which connection generation those probes used.
        static_assert(sizeof(RECEIPT_HEALTH_RECHECK_DELAYS) / sizeof(RECEIPT_HEALTH_RECHECK_DELAYS[0]) == MAX_RECEIPT_HEALTH_RECHECKS);
        if (argArmed < 0 || argArmed >= MAX_RECEIPT_HEALTH_RECHECKS) {
            return std::nullopt;
        }
        return RECEIPT_HEALTH_RECHECK_DELAYS[argArmed];
    }

    bool InteractRun::healthRecheckFits(std::chrono::steady_clock::time_point argNow, std::chrono::seconds argDelay,
        std::chrono::steady_clock::time_point argDeadline) {
        // Landing on the deadline is too late. The receipt wait still owns that instant.
        if (argNow >= argDeadline) {
            return false;
        }
        return argDeadline - argNow > argDelay;
    }

    bool InteractRun::healthProbeMayReport(HealthProbeRole argRole, bool argReachable, std::uint64_t argProbeGeneration,
        std::uint64_t argLiveGeneration, bool argSocketOpen) {
        // A closed socket, or a probe that never named a generation, changes nothing.
        if (!argSocketOpen || argProbeGeneration == 0) {
            return false;
        }
        // The recovery probe's success is ordinary reachability. Another failure may already have moved
        // the generation; that success still means the server answered.
        if (argRole == HealthProbeRole::Reachable && argReachable) {
            return true;
        }
        return argProbeGeneration == argLiveGeneration;
    }

    bool InteractRun::healthProbeMayDisarm(HealthProbeRole argRole, std::uint64_t argProbeGeneration, std::uint64_t argLiveGeneration,
        bool argSocketOpen, HealthProbeRole argOwner, std::uint64_t argOwnerGeneration) {
        // The receipt probe leaves the down mark set. Its own callback, and a reachable callback that
        // happens to name the same generation, must not clear it.
        if (argRole != HealthProbeRole::Reachable || argOwner != HealthProbeRole::Reachable) {
            return false;
        }
        // One step past the probe is the failure this reachable probe just recorded.
        return argSocketOpen && argProbeGeneration != 0 && argOwnerGeneration == argProbeGeneration &&
            argLiveGeneration == argProbeGeneration + 1;
    }

    bool InteractRun::healthProbeMayReleaseReceipt(HealthProbeRole argRole, std::uint64_t argProbeGeneration,
        std::uint64_t argQueuedGeneration, bool argQueued) {
        // The queue mark belongs to the receipt probe that is still in flight. A reachable callback never holds it.
        return argRole == HealthProbeRole::Receipt && argQueued && argProbeGeneration != 0 && argProbeGeneration == argQueuedGeneration;
    }

    bool InteractRun::receiptProbeArmsRetry(bool argWithdrawn, bool argConnected, bool argReported, bool argOpenAndDown) {
        // A withdrawn probe was not written. Arming again would retry a request that never left.
        if (argWithdrawn) {
            return false;
        }
        // A transport failure leaves the down mark set. The receipt wait may spend one remaining delay.
        if (!argConnected) {
            return true;
        }
        // A success the handshake kept is recovered there. An ignored success retries only on an open socket
        // that is still down. A closed socket is not a retry.
        return !argReported && argOpenAndDown;
    }

    bool InteractRun::recheckRefusalRearms(bool argQueued, std::uint64_t argPublishedGeneration, std::uint64_t argLiveGeneration) {
        // The probe was queued, so its own callback owns the next delay. A refusal on the same generation
        // will not change by waiting. A generation that moved can take the next delay without spending the cap.
        return !argQueued && argPublishedGeneration != argLiveGeneration;
    }

    InteractRun::MissedRecovery InteractRun::missedRecovery(const MissedRecoveryFacts& argFacts) {
        // A probe already in flight owns the next delay. Another load, or a deadline that has passed, is not this wait.
        if (!argFacts.loadMatches || !argFacts.deadlineOpen || argFacts.probeInFlight) {
            return MissedRecovery::Leave;
        }
        // The body is already stored, so the existing receipt wait can take this failure now.
        if (argFacts.sealed) {
            return MissedRecovery::ArmNow;
        }
        // Recorded steps, or a restore still on the game thread, become one receipt. Keep this wake until that store.
        if (argFacts.partialWork) {
            return MissedRecovery::Remember;
        }
        return MissedRecovery::Leave;
    }

    InteractRun::DeferredRecovery InteractRun::deferredRecovery(const DeferredRecoveryFacts& argFacts) {
        // One remembered failure arms one recheck. The same sealed body is posted when the connection can take it.
        // A second call finds the wake already consumed, already armed, past the cap, or landing on the deadline.
        if (!argFacts.remembered || !argFacts.sealed || argFacts.compatible || argFacts.alreadyArmed || !argFacts.capOpen ||
            !argFacts.delayFits) {
            return DeferredRecovery::None;
        }
        return DeferredRecovery::Arm;
    }

    InteractRun::ReceiptDisposition InteractRun::classifyReceipt(const ReceiptReport& argReport) {
        // The server already recorded this receipt for the load that owns it. A newer send does not erase that.
        if (argReport.proven && argReport.sameLoad) {
            return ReceiptDisposition::Accept;
        }
        // A late refusal, a withdrawn stale send, or an answer after the load changed, must not clear the send that replaced it.
        if (!argReport.currentSend || !argReport.sameLoad) {
            return ReceiptDisposition::Ignore;
        }
        // The server expiry has passed. Retrying would not extend it, including after a transport failure.
        if (argReport.late) {
            return ReceiptDisposition::Terminal;
        }
        if (argReport.withdrawn) {
            return ReceiptDisposition::Hold;
        }
        // ApiClient treats proxy 502, 503 and 504 as the API being down, the same as no HTTP answer.
        if (argReport.status == 0 || argReport.status == 502 || argReport.status == 503 || argReport.status == 504) {
            return argReport.attempts < MAX_RECEIPT_ATTEMPTS ? ReceiptDisposition::Retry : ReceiptDisposition::Hold;
        }
        // HTTP 400 and 409 stop here, and so does every other answered status. Nothing is restored again.
        return ReceiptDisposition::Terminal;
    }

    InteractRun::RecoveryDecision InteractRun::recoveryDecision(const RecoveryTicket& argTicket, const RecoveryNow& argNow) {
        // The stored body is compared, not rewritten. A different load or a passed deadline forgets it.
        if (argTicket.loadEpoch == 0 || argTicket.playthroughId.empty() || argTicket.sessionId.empty() || !argTicket.body.is_object()) {
            return RecoveryDecision::Clear;
        }
        const auto playthrough = argTicket.body.find("playthrough_id");
        const auto session = argTicket.body.find("session_id");
        const auto steps = argTicket.body.find("steps");
        if (playthrough == argTicket.body.end() || session == argTicket.body.end() || steps == argTicket.body.end() || !playthrough->is_string() ||
            !session->is_string() || !steps->is_array() || steps->empty()) {
            return RecoveryDecision::Clear;
        }
        if (playthrough->get<std::string>() != argTicket.playthroughId || session->get<std::string>() != argTicket.sessionId) {
            return RecoveryDecision::Clear;
        }
        if (!argTicket.body.contains("run_id") || !argTicket.body.contains("request_id") || !argTicket.body.contains("target_rid")) {
            return RecoveryDecision::Clear;
        }
        const auto deadline = expiresAt(argTicket.expiresAt);
        if (!deadline || argNow.now > *deadline || argNow.loadEpoch != argTicket.loadEpoch || argNow.playthroughId != argTicket.playthroughId ||
            argNow.sessionId != argTicket.sessionId) {
            return RecoveryDecision::Clear;
        }
        return argNow.compatible ? RecoveryDecision::Resend : RecoveryDecision::Hold;
    }

    std::optional<nlohmann::json> InteractRun::receiptObject(const Binding& argBinding, std::string_view argRunId, const std::vector<Step>& argSteps,
        const std::vector<Record>& argRecords) {
        // Builds one receipt. A row that does not match the rules is refused instead of posted with a guessed field.
        if (!Uuid::isValid(argRunId) || !sameBinding(argBinding, argBinding) || !recordsMatchPlan(argSteps, argRecords)) {
            return std::nullopt;
        }
        nlohmann::json steps = nlohmann::json::array();
        for (const auto& record : argRecords) {
            const char* outcome = outcomeWire(record.outcome);
            if (!outcome) {
                return std::nullopt;
            }
            nlohmann::json row = {{"index", record.index}, {"effect", record.effect}, {"outcome", outcome}};
            if (record.outcome == Outcome::Applied) {
                row["observed"] = {{"av", record.observed->av}, {"before", record.observed->before}, {"after", record.observed->after}};
            } else {
                row["reason"] = record.reason;
            }
            steps.push_back(std::move(row));
        }
        return nlohmann::json{{"run_id", argRunId}, {"request_id", argBinding.requestId}, {"session_id", argBinding.sessionId},
            {"playthrough_id", argBinding.playthroughId}, {"target_rid", argBinding.targetRid}, {"steps", std::move(steps)}};
    }
}

// Pure checks for one player Interact composition: the plan, the step order and the receipt body.
// No game objects and no network calls live here. The game-side run uses these results as they are.
// See docs/design/plugin-actions.md.

#pragma once

#include "core/Uuid.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace chim {
    // Sequencing and validation for heal, restore_stamina and restore_magicka.
    class InteractRun {
    public:
        static constexpr auto CAPABILITY = "interact_compositions";
        static constexpr int MAX_STEPS = 5;
        static constexpr int MIN_VALUE = 1;
        static constexpr int MAX_VALUE = 100;
        static constexpr int DEADLINE_SECONDS = 15;
        // One original send and one same-load retry. A third send is not started for status 0 or 503.
        static constexpr int MAX_RECEIPT_ATTEMPTS = 2;
        static constexpr int MAX_REVISION = 2147483647;
        // A witnessed increase may be this much above the requested value and still count.
        static constexpr double WITNESS_SLACK = 0.05;

        static constexpr auto REASON_DEPENDENCY = "dependency";
        static constexpr auto REASON_FOLLOWS_UNCERTAIN = "follows_uncertain";
        static constexpr auto REASON_DEADLINE = "deadline";
        static constexpr auto REASON_ALREADY_FULL = "already_full";
        static constexpr auto REASON_NO_CHANGE = "no_change";
        static constexpr auto REASON_TARGET_CHANGED = "target_changed";
        static constexpr auto REASON_TARGET_DEAD = "target_dead";
        static constexpr auto REASON_OUT_OF_REACH = "out_of_reach";
        static constexpr auto REASON_TARGET_UNAVAILABLE = "target_unavailable";
        static constexpr auto REASON_UNWITNESSED = "unwitnessed";
        static constexpr auto REASON_UNBOUNDED = "unbounded";
        // A step that was not run because the connection dropped between steps.
        static constexpr auto REASON_INTERRUPTED = "interrupted";

        enum class Outcome : std::uint8_t { Applied, Refused, Failed, Expired, Skipped, Unknown };

        // One ordered step from a run answer. requires names earlier indexes only.
        struct Step {
            int index = 0;
            std::string effect;
            double value = 0;
            std::vector<int> dependencies;
            bool alive = false;
        };

        // Literal actor-value reading around one restore. av is health, stamina or magicka.
        struct Witness {
            std::string av;
            double before = 0.0;
            double after = 0.0;
        };

        struct Record {
            int index = 0;
            std::string effect;
            Outcome outcome = Outcome::Unknown;
            const char* reason = nullptr;
            std::optional<Witness> observed;
        };

        // The identities one run keeps from the moment it is admitted until it settles or is dropped.
        struct Binding {
            std::uint64_t connection = 0;
            std::uint64_t loadEpoch = 0;
            std::string playthroughId;
            std::string sessionId;
            std::string requestId;
            std::string targetRid;
            std::uint32_t targetFormId = 0;
            std::uint32_t targetHandle = 0;
            std::string compositionId;
            std::uint64_t compositionRev = 0;
        };

        struct ListedStep {
            std::string effect;
            double value = 0;
        };

        // One composition row the server list offered. Narration text is not part of this row.
        struct ListedComposition {
            std::string id;
            std::uint64_t revision = 0;
            std::string label;
            std::string target;
            std::vector<ListedStep> steps;
        };

        struct Catalog {
            std::string revSet;
            std::vector<ListedComposition> compositions;
        };

        struct Admission {
            std::string runId;
            std::string expiresAt;
            std::vector<Step> steps;
        };

        // True only when server.capabilities.interact_compositions is the JSON boolean true.
        static bool capabilityOn(const nlohmann::json& argCapabilities);

        // The three restores this build can witness, each with integer version 1.
        static nlohmann::json supportedEffects();

        // True when every bound field still names the same connection, load, playthrough, request,
        // target and composition revision. A zero or empty field does not match.
        static bool sameBinding(const Binding& argOrigin, const Binding& argNow);

        // Steps the client is willing to run. A bad step, an unknown effect or an extra key rejects the whole plan.
        static std::optional<std::vector<Step>> parseSteps(const nlohmann::json& argSteps);

        // The list answer. One bad composition is left out. A bad document is refused entirely.
        static std::optional<Catalog> parseCatalog(const nlohmann::json& argBody);

        // What a list callback may do to the generation that is in flight.
        enum class CatalogDisposition : std::uint8_t { Keep, Refuse, Ignore };

        // The generations a list callback is compared with. fetchGeneration 0 means the token was cleared.
        struct CatalogReport {
            std::uint64_t callbackGeneration = 0;
            std::uint64_t fetchGeneration = 0;
            std::uint64_t liveGeneration = 0;
            bool success = false;
        };

        // Ignore a callback from another generation, so it cannot clear a newer fetch or report that
        // generation's refusal. Keep a successful list for the live generation even when the token was cleared.
        static CatalogDisposition classifyCatalog(const CatalogReport& argReport);

        // True while argNow is still at or before the admission deadline. One second later it is closed.
        static bool admissionCurrent(std::chrono::steady_clock::time_point argDeadline, std::chrono::steady_clock::time_point argNow);

        // The run answer. deadline_s must be 15. The steps are parsed again here, on their own.
        static std::optional<Admission> parseAdmission(const nlohmann::json& argBody);

        // True when argPlan names the same effects and magnitudes, in the same order, as argOffer.
        // A different count, order, name or fractional amount does not match. Dependencies are not compared.
        static bool sameOffer(const std::vector<ListedStep>& argOffer, const std::vector<Step>& argPlan);

        // The run request body. effects_supported is the fixed three-effect list.
        static nlohmann::json runRequest(const Binding& argBinding);

        // True when the increase is finite, names this effect's actor value, and is at most value plus slack.
        static bool witnessAccepts(const Step& argStep, const Witness& argWitness);

        // The actor value name for a known effect, or nothing.
        static const char* actorValueName(std::string_view argEffect);

        // Wire word for a composition outcome. Never a plugin completion word such as succeeded.
        static const char* outcomeWire(Outcome argOutcome);

        // True for an in-memory plugin completion shape. That shape is not a composition receipt.
        static bool isPluginCompletion(const nlohmann::json& argObject);

        // Orders parsed steps. An expired or unknown step is not run again, and later steps are skipped.
        class Sequence {
        public:
            struct Next {
                enum class Action : std::uint8_t { Execute, Skip, Expire, Finished };

                Action action = Action::Finished;
                int index = -1;
                const char* reason = nullptr;
            };

            // An empty or oversized plan finishes immediately and runs nothing.
            explicit Sequence(std::vector<Step> argSteps);

            // Remembers the deadline of the next unrecorded step. A second call keeps the first deadline.
            void arm(std::chrono::steady_clock::time_point argDeadline);

            // What to do with the next unrecorded step at argNow. Does not record it.
            Next next(std::chrono::steady_clock::time_point argNow) const;

            // Records argSeen when it is still exactly next(argNow). A second record of that step is refused.
            // Applied without an acceptable witness is stored as unknown and is not tried again.
            bool settle(std::chrono::steady_clock::time_point argNow, const Next& argSeen, Outcome argOutcome, const char* argReason,
                std::optional<Witness> argObserved);

            bool complete() const;

            // Records every step that has not run yet, without executing one. A step that would have run
            // becomes unknown/interrupted. A step the order would already skip or expire keeps that result.
            // A second call leaves the records unchanged.
            bool interrupt(std::chrono::steady_clock::time_point argNow);

            const std::vector<Step>& steps() const { return plan; }
            const std::vector<Record>& records() const { return done; }

        private:
            std::vector<Step> plan;
            std::vector<Record> done;
            std::vector<std::optional<std::chrono::steady_clock::time_point>> deadlines;
        };

        // The receipt body for a finished sequence. The steps supply the values the witness is checked against.
        // A plugin completion cannot be passed here.
        static std::optional<nlohmann::json> receiptObject(const Binding& argBinding, std::string_view argRunId, const std::vector<Step>& argSteps,
            const std::vector<Record>& argRecords);

        // The server's UTC expiry, YYYY-MM-DDTHH:MM:SSZ. Empty when the text is not that form.
        static std::optional<std::chrono::system_clock::time_point> expiresAt(std::string_view argText);

        // One sealed receipt waiting to be posted. The body is the exact JSON that will be sent again.
        struct RecoveryTicket {
            nlohmann::json body;
            std::string expiresAt;
            std::uint64_t loadEpoch = 0;
            std::string playthroughId;
            std::string sessionId;
        };

        // The load and connection the receipt would be posted into.
        struct RecoveryNow {
            std::uint64_t loadEpoch = 0;
            std::string playthroughId;
            std::string sessionId;
            bool compatible = false;
            std::chrono::system_clock::time_point now{};
        };

        enum class RecoveryDecision : std::uint8_t { Resend, Hold, Clear };

        // What one receipt answer may do. Accept records it. Retry and Hold stay on this load.
        // Terminal reports the answer, including HTTP 400 and 409. Ignore leaves a newer send alone.
        enum class ReceiptDisposition : std::uint8_t { Accept, Retry, Hold, Terminal, Ignore };

        // attempts counts sends already started for this generation, including the one that just answered.
        struct ReceiptReport {
            int status = 0;
            bool withdrawn = false;
            bool proven = false;
            bool sameLoad = false;
            bool currentSend = false;
            int attempts = 0;
        };

        // A recorded or duplicate answer on the original load is Accept even when that send is no longer current.
        // A refusal or a transport failure from another send is Ignore. Status 0 and 503 retry until the cap, then Hold.
        static ReceiptDisposition classifyReceipt(const ReceiptReport& argReport);

        // Resend while the playthrough, load and session still match and the deadline has not passed.
        // Hold keeps the same body when the connection is down. Clear forgets it on a new load or after expiry.
        // The ticket is not modified.
        static RecoveryDecision recoveryDecision(const RecoveryTicket& argTicket, const RecoveryNow& argNow);
    };
}

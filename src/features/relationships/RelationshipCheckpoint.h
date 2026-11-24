// Owns the applied relationship token and its exact binding to one load.
#pragma once

#include "core/LoadEpoch.h"
#include "core/Uuid.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <vector>

namespace chim {
    class RelationshipCheckpoint {
    public:
        struct Operation {
            LoadSession session;
            std::uint64_t generation;
            std::string parent;
            std::string grant;
        };

        // Freeze the full qualified witness before an asynchronous dialogue operation.
        static std::optional<Operation> begin(const LoadSession& argSession) {
            std::lock_guard lock(mutex);
            if (!session || *session != argSession || grant.empty() || !advance()) {
                return std::nullopt;
            }
            return Operation{*session, generation, token, grant};
        }

        // Binds this optional echo to the original request's copied session and chain.
        static nlohmann::json requestContext(const LoadSession& argSession, const std::string& argChain) {
            std::lock_guard lock(mutex);
            if (!session || *session != argSession || grant.empty() || argChain.empty() || !advance()) {
                return nullptr;
            }
            chain = argChain;
            return {{"version", 1}, {"grant", grant}, {"token", token.empty() ? nlohmann::json(nullptr) : nlohmann::json(token)},
                {"evidence_ids", evidence}};
        }

        // A queued result may use only the grant and generation frozen by its current request.
        static std::optional<Operation> witness(const LoadSession& argSession, const std::string& argChain) {
            std::lock_guard lock(mutex);
            if (!session || *session != argSession || grant.empty() || chain != argChain ||
                generation == std::numeric_limits<std::uint64_t>::max()) {
                return std::nullopt;
            }
            return Operation{*session, generation, token, grant};
        }

        // Receipts name only evidence already checked against their own published exchange.
        static void acknowledgeEvidence(const Operation& argOperation, const std::string& argEvidence) {
            std::lock_guard lock(mutex);
            if (session && *session == argOperation.session && grant == argOperation.grant &&
                evidence.size() < 32 && std::find(evidence.begin(), evidence.end(), argEvidence) == evidence.end()) {
                evidence.push_back(argEvidence);
            }
        }

        // Drop echoed IDs once the exact request result confirms that the server has seen them.
        static void forgetEvidence(const Operation& argOperation, const std::vector<std::string>& argSeen) {
            std::lock_guard lock(mutex);
            if (matches(argOperation)) {
                std::erase_if(evidence, [&](const std::string& id) {
                    return std::find(argSeen.begin(), argSeen.end(), id) != argSeen.end();
                });
            }
        }


        // End pending offer application on explicit input cancellation without losing settled evidence.
        static void invalidateRequest() {
            std::lock_guard lock(mutex);
            chain.clear();
            advance();
        }

        // Revoke this operation before external cancellation without cancelling a newer one.
        static void cancel(const Operation& argOperation) {
            std::lock_guard lock(mutex);
            if (matches(argOperation)) {
                advance();
            }
        }

        // Commit an immutable offer only after its carrying exchange fully settles.
        static bool apply(const Operation& argOperation, std::string argChild) {
            if (!Uuid::isValid(argChild) || argChild == argOperation.parent || argOperation.grant.empty()) {
                return false;
            }
            std::lock_guard lock(mutex);
            if (!matches(argOperation)) {
                return false;
            }
            token.swap(argChild);
            record = Record::Present;
            return true;
        }

    private:
        friend class SaveState;
        enum class Record { Missing, Present, Invalid };
        struct Snapshot {
            Record record;
            std::array<char, 36> token{};
        };
        struct LoadRequest {
            Operation operation;
            Record record;
        };

        static constexpr std::uint32_t RECORD_TYPE = 'RELT';
        static constexpr std::uint32_t RECORD_VERSION = 1;

        // Caller owns the lock. A saturated generation refuses more work until rebind.
        static bool advance() {
            if (generation == std::numeric_limits<std::uint64_t>::max()) {
                return false;
            }
            return ++generation != std::numeric_limits<std::uint64_t>::max();
        }

        // Caller owns the lock. Compare the frozen witness to the whole current binding.
        static bool matches(const Operation& argOperation) {
            return session && *session == argOperation.session && generation == argOperation.generation &&
                   generation != std::numeric_limits<std::uint64_t>::max() && token == argOperation.parent &&
                   grant == argOperation.grant && record != Record::Invalid;
        }

        // Enable relationship operations only when the process can save their applied token.
        static void enableSerialization() {
            std::lock_guard lock(mutex);
            serializationAvailable = true;
        }

        // Close the old binding before withdrawal. Its last applied value remains until revert.
        static void invalidate() {
            std::lock_guard lock(mutex);
            session.reset();
            grant.clear();
            chain.clear();
            evidence.clear();
        }

        // Prepare an empty, unqualified value before reading the next co-save.
        static void reset() {
            std::lock_guard lock(mutex);
            session.reset();
            grant.clear();
            chain.clear();
            evidence.clear();
            token.clear();
            record = Record::Missing;
        }

        // Bind an exact copy before dispatching the load message that can grant eligibility.
        static void bind(const LoadSession& argSession) {
            std::lock_guard lock(mutex);
            if (serializationAvailable) {
                session = argSession;
                generation = 0;
                grant.clear();
                chain.clear();
                evidence.clear();
            }
        }

        // Freeze the record and binding together for the existing save.loaded exchange.
        static std::optional<LoadRequest> captureLoad(const LoadSession& argSession) {
            std::lock_guard lock(mutex);
            if (!session || *session != argSession || !grant.empty() || !advance()) {
                return std::nullopt;
            }
            return LoadRequest{Operation{*session, generation, token, {}}, record};
        }

        // A grant confirms only the exact requested token, including a missing legacy record. A retained
        // token replaces it in the same step, so new saves and the next request carry the server's choice.
        static bool acknowledgeLoad(const Operation& argOperation, std::string argGrant, std::optional<std::string> argRetained) {
            if (!argOperation.grant.empty() || !Uuid::isValid(argGrant) ||
                (argRetained && (!Uuid::isValid(*argRetained) || *argRetained == argOperation.parent))) {
                return false;
            }
            std::lock_guard lock(mutex);
            if (!matches(argOperation)) {
                return false;
            }
            grant.swap(argGrant);
            if (argRetained) {
                token.swap(*argRetained);
                record = Record::Present;
            }
            return true;
        }

        // Copy once under the feature lock. SKSE I/O never holds it.
        static Snapshot snapshot() {
            std::lock_guard lock(mutex);
            Snapshot value{record};
            token.copy(value.token.data(), value.token.size());
            return value;
        }

        // Preserve invalid state as zero bytes instead of writing a valid-looking token.
        static void write(SKSE::SerializationInterface& argInterface, const Snapshot& argValue) {
            if (argValue.record == Record::Missing) {
                return;
            }
            const auto length = static_cast<std::uint32_t>(argValue.token.size());
            if (!argInterface.OpenRecord(RECORD_TYPE, RECORD_VERSION) ||
                !argInterface.WriteRecordData(argValue.token.data(), length)) {
                spdlog::error("relationship_checkpoint_write_failed");
            }
        }

        // Refuse duplicate, malformed and unsupported records. Do not hold the lock during SKSE I/O.
        static void read(SKSE::SerializationInterface& argInterface, std::uint32_t argVersion, std::uint32_t argLength) {
            std::array<char, 36> bytes{};
            const std::string_view loaded(bytes.data(), bytes.size());
            const bool valid = argVersion == RECORD_VERSION && argLength == bytes.size() &&
                argInterface.ReadRecordData(bytes.data(), argLength) == argLength && Uuid::isValid(loaded);
            {
                std::lock_guard lock(mutex);
                if (!session && record == Record::Missing && valid) {
                    token.assign(loaded);
                    record = Record::Present;
                    return;
                }
                session.reset();
                grant.clear();
                chain.clear();
                evidence.clear();
                token.clear();
                record = Record::Invalid;
            }
            spdlog::warn("relationship_checkpoint_record_invalid version={} length={}", argVersion, argLength);
        }

        static inline std::mutex mutex;
        static inline bool serializationAvailable = false;
        static inline std::optional<LoadSession> session;
        static inline std::uint64_t generation = 0;
        static inline std::string grant;
        static inline std::string chain;
        static inline std::vector<std::string> evidence;
        static inline std::string token;
        static inline Record record = Record::Missing;
    };
}

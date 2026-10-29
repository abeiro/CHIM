// Implements LocationQueryProtocol: the strict chim.request/1 reader and the location result body
// RequestHandler posts. The reader keeps the exact order of the checks it replaces, so the first failure,
// and therefore the logged reason and whether the ID is retained, is unchanged. No HTTP, game or clock here.

#include "features/location/LocationQueryProtocol.h"

#include "core/ApiWire.h"

#include <cmath>

namespace chim {
    namespace {
        using json = nlohmann::json;
        using api::expiryMember;
        using api::stringMember;

        constexpr auto SCHEMA = "chim.request/1";
        constexpr auto KIND_PLAYER_LOCATION = "game.player_location";
    }

    // Request IDs are validated before any route is built.
    std::string LocationQueryProtocol::requestPath(const std::string& argRequestId) {
        return "/api/v1/requests/" + argRequestId;
    }

    // Request IDs are validated before any route is built.
    std::string LocationQueryProtocol::resultPath(const std::string& argRequestId) {
        return "/api/v1/game/requests/" + argRequestId + "/result";
    }

    // Checks the envelope, then the kind. A diagnostic is inert data and is not bound to the connection. A
    // player-location query is retained from the moment its kind is accepted, before its target, status and
    // expiry are checked, so a rejected query is not handled again while its ID stays in the recent-ID cache.
    StoredRequest LocationQueryProtocol::readRequest(const std::string& argBody, const std::string& argRequestId, const std::string& argClientId) {
        StoredRequest result;
        const auto    doc = parseBoundedJson(argBody);
        if (!doc.is_object()) {
            result.rejection = "malformed_json";
            return result;
        }
        const auto* schema = stringMember(doc, "schema");
        const auto* requestId = stringMember(doc, "request_id");
        const auto* kind = stringMember(doc, "kind");
        const auto* status = stringMember(doc, "status");
        const auto* target = stringMember(doc, "client_id");
        if (!schema || *schema != SCHEMA || !requestId || !kind || !status || !target) {
            result.rejection = "malformed_envelope";
            return result;
        }
        if (*requestId != argRequestId) {
            result.rejection = "request_id_mismatch";
            return result;
        }

        if (*kind == KIND_DIAGNOSTIC) {
            const auto payload = doc.find("result");
            if (*status != "completed" || payload == doc.end() || !payload->is_object() || payload->size() != 1 ||
                !stringMember(*payload, "text")) {
                result.rejection = "malformed_diagnostic";
                return result;
            }
            result.kind = StoredRequestKind::DIAGNOSTIC;
            result.diagnosticPayload = dumpJson(*payload);
            return result;
        }
        if (*kind != KIND_PLAYER_LOCATION) {
            result.rejection = "unknown_kind";
            return result;
        }

        result.kind = StoredRequestKind::PLAYER_LOCATION;
        if (argClientId.empty() || *target != argClientId) {
            result.rejection = "wrong_target";
            return result;
        }
        if (*status != "pending") {
            result.rejection = "not_pending status=" + escapeControls(*status);
            return result;
        }
        result.expiresMs = expiryMember(doc);
        if (result.expiresMs < 0) {
            result.rejection = "invalid_expiry";
        }
        return result;
    }

    // A completed result carries the cell, worldspace, location, position and load generation; a capture
    // error, or a position the game could not give as finite numbers, is sent as a failed result.
    LocationResult LocationQueryProtocol::resultBody(const std::string& argClientId, const CaptureOutcome& argOutcome) {
        LocationResult result;
        result.errorCode = argOutcome.errorCode;
        auto errorMessage = argOutcome.errorMessage;
        json body = { { "client_id", argClientId } };
        if (result.errorCode.empty()) {
            const auto& loc = argOutcome.location;
            if (!std::isfinite(loc.x) || !std::isfinite(loc.y) || !std::isfinite(loc.z)) {
                result.errorCode = "GAME_NOT_READY";
                errorMessage = "player position is not available";
            } else {
                body["status"] = "completed";
                body["result"] = {
                    { "cell", { { "id", formIdHex(loc.cell.id) }, { "name", optionalText(loc.cell.name) }, { "interior", loc.interior } } },
                    { "worldspace", loc.worldspace ? formJson(*loc.worldspace) : json(nullptr) },
                    { "location", loc.location ? formJson(*loc.location) : json(nullptr) },
                    { "position", { { "x", loc.x }, { "y", loc.y }, { "z", loc.z } } },
                    { "load_generation", loc.loadGeneration },
                };
            }
        }
        if (!result.errorCode.empty()) {
            body["status"] = "failed";
            body["error"] = { { "code", result.errorCode }, { "message", errorMessage } };
        }
        result.status = body["status"].get<std::string>();
        result.body = dumpJson(body);
        return result;
    }

    // A 200 acknowledges a query result only if it accepted it for this request, client and exact terminal
    // outcome. The sent body is compared as the server parsed it, so both sides are compared as parsed JSON.
    bool LocationQueryProtocol::acknowledgesResult(const std::string& argAck, const std::string& argRequestId, const std::string& argSent) {
        const auto ack = parseBoundedJson(argAck);
        const auto submitted = parseBoundedJson(argSent);
        if (!ack.is_object() || !submitted.is_object()) {
            return false;
        }
        const auto accepted = ack.find("accepted");
        const auto request = ack.find("request");
        if (accepted == ack.end() || *accepted != true || request == ack.end() || !request->is_object()) {
            return false;
        }
        const auto* requestId = stringMember(*request, "request_id");
        const auto* clientId = stringMember(*request, "client_id");
        const auto* status = stringMember(*request, "status");
        const auto* submittedClient = stringMember(submitted, "client_id");
        const auto* submittedStatus = stringMember(submitted, "status");
        if (!requestId || !clientId || !status || !submittedClient || !submittedStatus || *requestId != argRequestId ||
            *clientId != *submittedClient || *status != *submittedStatus) {
            return false;
        }
        const char* outcomeKey = *submittedStatus == "completed" ? "result" : "error";
        const auto  stored = request->find(outcomeKey);
        const auto  sent = submitted.find(outcomeKey);
        return stored != request->end() && sent != submitted.end() && *stored == *sent;
    }
}

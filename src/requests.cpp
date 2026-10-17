#include "requests.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <thread>

namespace chim
{
	// Defined in transport.cpp: nlohmann parse with a nesting-depth bound; discarded on any failure.
	nlohmann::json parse_bounded_json(const std::string& a_text);

	namespace
	{
		using json = nlohmann::json;

		// Every HTTP exchange is bounded: TCP connect, each read/write, the
		// whole request (max timeout) and the response body size. These waits
		// happen on the network worker and pause WebSocket receipt meanwhile.
		constexpr auto        kHttpConnectTimeout = std::chrono::seconds(2);
		constexpr auto        kHttpIoTimeout = std::chrono::seconds(2);
		constexpr auto        kHttpMaxTimeout = std::chrono::milliseconds(3000);
		constexpr std::size_t kMaxResponseBytes = 16384;
		constexpr auto        kCaptureWait = std::chrono::milliseconds(2000);
		// A query needs time for capture plus the result POST; with less left it is treated as expired.
		constexpr long long   kMinQueryBudgetMs = 500;
		// The server's TTL limit (300 s); a larger expires_in_ms is refused as malformed.
		constexpr long long   kMaxQueryBudgetMs = 300000;
		// The one captured result body may be posted at most this many times, all
		// within the local deadline, when no valid acknowledgement arrives.
		constexpr int         kMaxResultPosts = 3;
		constexpr auto        kResultPostBackoff = std::chrono::milliseconds(250);
		constexpr auto        kMinPostAttempt = std::chrono::milliseconds(200);
		constexpr std::size_t kRecentIds = 64;
		constexpr auto        kSchema = "chim.request/1";
		constexpr auto        kKindDiagnostic = "diagnostic.result";
		constexpr auto        kKindPlayerLocation = "game.player_location";

		bool valid_authority(std::string_view a_authority)
		{
			if (a_authority.empty() || a_authority.size() > 255) {
				return false;
			}
			return std::all_of(a_authority.begin(), a_authority.end(), [](char c) {
				return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
				       c == '.' || c == '-' || c == ':' || c == '[' || c == ']';
			});
		}

		// Returns a string member, or nullptr when it is missing or not a string.
		const std::string* string_member(const json& a_object, const char* a_key)
		{
			const auto it = a_object.find(a_key);
			return it != a_object.end() && it->is_string() ? &it->get_ref<const std::string&>() : nullptr;
		}

		std::string form_id_hex(std::uint32_t a_id)
		{
			char buffer[9]{};
			std::snprintf(buffer, sizeof(buffer), "%08X", a_id);
			return buffer;
		}

		json form_json(const FormRef& a_form)
		{
			return { { "id", form_id_hex(a_form.id) }, { "name", a_form.name ? json(*a_form.name) : json(nullptr) } };
		}

		// Game strings are not guaranteed to be UTF-8; invalid bytes become U+FFFD instead of throwing.
		std::string dump(const json& a_value)
		{
			return a_value.dump(-1, ' ', false, json::error_handler_t::replace);
		}

		httplib::Client make_client(const std::string& a_apiBase, std::chrono::milliseconds a_maxTimeout = kHttpMaxTimeout)
		{
			httplib::Client client(a_apiBase);
			client.set_connection_timeout(kHttpConnectTimeout);
			client.set_read_timeout(kHttpIoTimeout);
			client.set_write_timeout(kHttpIoTimeout);
			client.set_max_timeout(a_maxTimeout);
			client.set_payload_max_length(kMaxResponseBytes);
			client.set_keep_alive(false);
			client.set_follow_location(false);
			return client;
		}

		// Statuses after which the same body may be posted again: the app or its proxy was unavailable.
		bool transient_status(int a_status)
		{
			return a_status == 502 || a_status == 503 || a_status == 504;
		}

		// A 200 acknowledges this submission only if it accepted it for this
		// request, client and exact terminal outcome (compared as parsed JSON).
		bool acknowledges(const json& a_ack, const std::string& a_requestId, const json& a_submitted)
		{
			if (!a_ack.is_object() || !a_submitted.is_object()) {
				return false;
			}
			const auto accepted = a_ack.find("accepted");
			const auto request = a_ack.find("request");
			if (accepted == a_ack.end() || *accepted != true || request == a_ack.end() || !request->is_object()) {
				return false;
			}
			const auto* requestId = string_member(*request, "request_id");
			const auto* clientId = string_member(*request, "client_id");
			const auto* status = string_member(*request, "status");
			const auto* submittedClient = string_member(a_submitted, "client_id");
			const auto* submittedStatus = string_member(a_submitted, "status");
			if (!requestId || !clientId || !status || !submittedClient || !submittedStatus || *requestId != a_requestId ||
				*clientId != *submittedClient || *status != *submittedStatus) {
				return false;
			}
			const char* outcomeKey = *submittedStatus == "completed" ? "result" : "error";
			const auto  stored = request->find(outcomeKey);
			const auto  sent = a_submitted.find(outcomeKey);
			return stored != request->end() && sent != a_submitted.end() && *stored == *sent;
		}
	}

	bool valid_request_id(std::string_view a_id)
	{
		if (a_id.empty() || a_id.size() > 64) {
			return false;
		}
		return std::all_of(a_id.begin(), a_id.end(), [](char c) {
			return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
		});
	}

	std::string api_base_from_ws_url(std::string_view a_wsUrl)
	{
		constexpr std::string_view scheme = "ws://";
		if (a_wsUrl.substr(0, scheme.size()) != scheme) {
			return {};
		}
		const auto rest = a_wsUrl.substr(scheme.size());
		const auto authority = rest.substr(0, rest.find('/'));
		return valid_authority(authority) ? "http://" + std::string(authority) : std::string();
	}

	std::string validate_api_base(std::string_view a_apiUrl)
	{
		constexpr std::string_view scheme = "http://";
		if (a_apiUrl.substr(0, scheme.size()) != scheme) {
			return {};
		}
		auto authority = a_apiUrl.substr(scheme.size());
		if (!authority.empty() && authority.back() == '/') {
			authority.remove_suffix(1);
		}
		return valid_authority(authority) ? "http://" + std::string(authority) : std::string();
	}

	RequestHandler::RequestHandler(std::string a_apiBase, Log& a_log, LocationSource& a_source) :
		_apiBase(std::move(a_apiBase)),
		_log(a_log),
		_source(a_source)
	{}

	bool RequestHandler::seen(const std::string& a_requestId) const
	{
		return std::find(_recent.begin(), _recent.end(), a_requestId) != _recent.end();
	}

	void RequestHandler::remember(const std::string& a_requestId)
	{
		if (!seen(a_requestId)) {
			_recent.push_back(a_requestId);
			if (_recent.size() > kRecentIds) {
				_recent.pop_front();
			}
		}
	}

	void RequestHandler::on_request_ready(const std::string& a_requestId, const std::string& a_clientId)
	{
		const std::string idField = "request_id=" + a_requestId;
		if (seen(a_requestId)) {
			_log.write("request_duplicate_ignored", idField);
			return;
		}
		_log.write("request_ready", idField);

		// The load context is copied before any HTTP, so a load that starts
		// during the fetch makes the later capture fail with LOAD_CHANGED. The
		// query's local deadline is measured from here, so fetch time is taken
		// out of the server's remaining budget, never added to it.
		const auto context = _source.load_context();
		const auto fetchStart = std::chrono::steady_clock::now();

		// Fetch failures are not remembered, so a later request.ready for the same ID may retry.
		auto       client = make_client(_apiBase);
		const auto response = client.Get("/api/v1/requests/" + a_requestId);
		if (!response) {
			_log.write("request_fetch_failed", idField + " error=" + httplib::to_string(response.error()));
			return;
		}
		if (response->status != 200) {
			_log.write("request_fetch_failed", idField + " http_status=" + std::to_string(response->status));
			return;
		}

		const auto doc = parse_bounded_json(response->body);
		const auto reject = [&](const char* a_reason) {
			_log.write("request_rejected", idField + " reason=" + a_reason);
		};
		if (!doc.is_object()) {
			reject("malformed_json");
			return;
		}
		const auto* schema = string_member(doc, "schema");
		const auto* requestId = string_member(doc, "request_id");
		const auto* kind = string_member(doc, "kind");
		const auto* status = string_member(doc, "status");
		const auto* target = string_member(doc, "client_id");
		if (!schema || *schema != kSchema || !requestId || !kind || !status || !target) {
			reject("malformed_envelope");
			return;
		}
		if (*requestId != a_requestId) {
			reject("request_id_mismatch");
			return;
		}

		if (*kind == kKindDiagnostic) {
			// Inert data: logged, never interpreted. Not bound to the current connection.
			const auto result = doc.find("result");
			if (*status != "completed" || result == doc.end() || !result->is_object() || result->size() != 1 ||
				!string_member(*result, "text")) {
				reject("malformed_diagnostic");
				return;
			}
			remember(a_requestId);
			_log.write("result_received", idField + " kind=" + kKindDiagnostic + " payload=" + escape_controls(dump(*result)));
			return;
		}
		if (*kind != kKindPlayerLocation) {
			reject("unknown_kind");
			return;
		}

		// From here the query is not handled again while its ID is retained in
		// the bounded recent-ID cache (kRecentIds, oldest evicted first).
		remember(a_requestId);
		if (a_clientId.empty() || *target != a_clientId) {
			reject("wrong_target");
			return;
		}
		if (*status != "pending") {
			_log.write("request_rejected", idField + " reason=not_pending status=" + escape_controls(*status));
			return;
		}
		const auto expires = doc.find("expires_in_ms");
		// Range-check in the JSON value's native signedness before any signed
		// conversion, so huge unsigned or negative values cannot overflow.
		long long expiresMs = -1;
		if (expires != doc.end()) {
			if (expires->is_number_unsigned()) {
				const auto value = expires->get<std::uint64_t>();
				if (value <= static_cast<std::uint64_t>(kMaxQueryBudgetMs)) {
					expiresMs = static_cast<long long>(value);
				}
			} else if (expires->is_number_integer()) {
				const auto value = expires->get<std::int64_t>();
				if (value >= 0 && value <= kMaxQueryBudgetMs) {
					expiresMs = value;
				}
			}
		}
		if (expiresMs < 0) {
			reject("invalid_expiry");
			return;
		}
		const auto localDeadline = fetchStart + std::chrono::milliseconds(expiresMs);
		if (localDeadline - std::chrono::steady_clock::now() < std::chrono::milliseconds(kMinQueryBudgetMs)) {
			reject("expired");
			return;
		}
		answer_location_query(a_requestId, a_clientId, context, localDeadline);
	}

	void RequestHandler::answer_location_query(const std::string& a_requestId, const std::string& a_clientId, const LoadContext& a_context,
		std::chrono::steady_clock::time_point a_localDeadline)
	{
		const std::string idField = "request_id=" + a_requestId;
		const auto        remaining = std::chrono::duration_cast<std::chrono::milliseconds>(a_localDeadline - std::chrono::steady_clock::now());
		const auto        wait = (std::min)(kCaptureWait, remaining - std::chrono::milliseconds(kMinQueryBudgetMs / 2));

		_log.write("query_capture_started", idField + " wait_ms=" + std::to_string(wait.count()) +
		                                        " load_generation=" + std::to_string(a_context.generation));
		CaptureOutcome outcome;
		try {
			outcome = _source.capture(a_context, wait);
		} catch (const std::exception&) {
			outcome = {};
			outcome.errorCode = "INTERNAL_ERROR";
			outcome.errorMessage = "capture failed";
		}
		if (std::chrono::steady_clock::now() >= a_localDeadline) {
			_log.write("query_dropped", idField + " reason=deadline_passed");
			return;
		}

		json body = { { "client_id", a_clientId } };
		if (outcome.errorCode.empty()) {
			const auto& loc = outcome.location;
			if (!std::isfinite(loc.x) || !std::isfinite(loc.y) || !std::isfinite(loc.z)) {
				outcome.errorCode = "GAME_NOT_READY";
				outcome.errorMessage = "player position is not available";
			} else {
				body["status"] = "completed";
				body["result"] = {
					{ "cell", { { "id", form_id_hex(loc.cell.id) }, { "name", loc.cell.name ? json(*loc.cell.name) : json(nullptr) }, { "interior", loc.interior } } },
					{ "worldspace", loc.worldspace ? form_json(*loc.worldspace) : json(nullptr) },
					{ "location", loc.location ? form_json(*loc.location) : json(nullptr) },
					{ "position", { { "x", loc.x }, { "y", loc.y }, { "z", loc.z } } },
					{ "load_generation", loc.loadGeneration },
				};
			}
		}
		if (!outcome.errorCode.empty()) {
			body["status"] = "failed";
			body["error"] = { { "code", outcome.errorCode }, { "message", outcome.errorMessage } };
		}

		// Serialized once. A retry re-sends these exact bytes and never captures
		// again; the server stores the first and answers an identical repeat as
		// a duplicate. 'submitted' is that body as the server will parse it.
		const auto serialized = dump(body);
		const auto submitted = parse_bounded_json(serialized);
		const auto summary = idField + " status=" + body["status"].get<std::string>() +
		                     (outcome.errorCode.empty() ? std::string() : " error_code=" + outcome.errorCode);
		for (int attempt = 1;; ++attempt) {
			const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(a_localDeadline - std::chrono::steady_clock::now());
			// A zero max timeout would mean unbounded in cpp-httplib, so at least 1 ms.
			auto       client = make_client(_apiBase, (std::max)(std::chrono::milliseconds(1), (std::min)(kHttpMaxTimeout, left)));
			const auto response = client.Post("/api/v1/game/requests/" + a_requestId + "/result", serialized, "application/json");
			const auto attemptField = " attempt=" + std::to_string(attempt);
			bool       retry = false;
			if (!response) {
				// Includes a lost acknowledgement: the server may already have stored the result.
				_log.write("query_result_post_failed", summary + attemptField + " error=" + httplib::to_string(response.error()));
				retry = true;
			} else if (response->status == 200) {
				const bool matched = acknowledges(parse_bounded_json(response->body), a_requestId, submitted);
				_log.write(matched ? "query_result_posted" : "query_result_ack_mismatch", summary + attemptField + " http_status=200");
				return;
			} else {
				_log.write("query_result_refused", summary + attemptField + " http_status=" + std::to_string(response->status));
				retry = transient_status(response->status);
			}
			if (!retry || attempt >= kMaxResultPosts ||
				a_localDeadline - std::chrono::steady_clock::now() < kResultPostBackoff + kMinPostAttempt) {
				if (retry) {
					_log.write("query_result_unacknowledged", summary + attemptField);
				}
				return;
			}
			std::this_thread::sleep_for(kResultPostBackoff);
		}
	}
}

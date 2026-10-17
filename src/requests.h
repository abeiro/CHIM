#pragma once

#include "transport.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace chim
{
	// A form copied out of the game as plain values. id is the runtime form ID.
	struct FormRef
	{
		std::uint32_t              id = 0;
		std::optional<std::string> name;  // empty game names are reported as null
	};

	// Observation of the player's position at capture time. Plain copied
	// values only; no game pointer ever leaves the game thread.
	struct PlayerLocation
	{
		FormRef                cell;
		bool                   interior = false;
		std::optional<FormRef> worldspace;
		std::optional<FormRef> location;
		float                  x = 0.0f;
		float                  y = 0.0f;
		float                  z = 0.0f;
		std::uint32_t          loadGeneration = 0;
	};

	struct CaptureOutcome
	{
		std::string    errorCode;  // empty when location is valid; otherwise a server-allowlisted code
		std::string    errorMessage;
		PlayerLocation location;
	};

	// Local load state copied as plain values. A capture is valid only while
	// the game still has exactly this context.
	struct LoadContext
	{
		std::uint32_t generation = 0;
		bool          loaded = false;
	};

	// Supplies game.player_location answers. Called on the network worker
	// only. load_context() reads atomics only and never touches the engine.
	// capture() must fail with LOAD_CHANGED unless the game still has
	// a_context when the game-thread read runs, and return within roughly a_wait.
	class LocationSource
	{
	public:
		virtual ~LocationSource() = default;
		virtual LoadContext    load_context() = 0;
		virtual CaptureOutcome capture(const LoadContext& a_context, std::chrono::milliseconds a_wait) = 0;
	};

	// Request IDs are 1-64 characters of A-Z a-z 0-9 _ - (the server's pattern).
	bool valid_request_id(std::string_view a_id);

	// "ws://host[:port]/path" -> "http://host[:port]"; empty if not a plain ws:// URL.
	std::string api_base_from_ws_url(std::string_view a_wsUrl);

	// Validates an explicit "http://host[:port]" (optional trailing "/"); empty if invalid.
	std::string validate_api_base(std::string_view a_apiUrl);

	// Handles request.ready notifications on the network worker: fetches the
	// stored request over HTTP, validates it, logs diagnostic results and
	// answers player-location queries. Only the configured API base is ever
	// contacted; URLs are never taken from messages.
	class RequestHandler
	{
	public:
		RequestHandler(std::string a_apiBase, Log& a_log, LocationSource& a_source);

		// Worker thread only. a_clientId is the current connection's welcome
		// client_id (empty if none has been received yet).
		void on_request_ready(const std::string& a_requestId, const std::string& a_clientId);

	private:
		bool seen(const std::string& a_requestId) const;
		void remember(const std::string& a_requestId);
		void answer_location_query(const std::string& a_requestId, const std::string& a_clientId, const LoadContext& a_context,
			std::chrono::steady_clock::time_point a_localDeadline);

		std::string             _apiBase;
		Log&                    _log;
		LocationSource&         _source;
		std::deque<std::string> _recent;  // at most 64 IDs, oldest evicted first; process-lifetime only
	};
}

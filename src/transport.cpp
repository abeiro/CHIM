#include "transport.h"

#include "requests.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <exception>
#include <memory>
#include <string>
#include <system_error>

namespace chim
{
	namespace
	{
		// Bounds for connect (TCP connect and HTTP 101 handshake), idle read
		// polling after the upgrade, reconnect and stop. The close
		// handshake wait is bounded separately by
		// CPPHTTPLIB_WEBSOCKET_CLOSE_TIMEOUT_SECOND (set in CMakeLists.txt).
		constexpr auto        kConnectTimeout = std::chrono::seconds(2);
		constexpr auto        kWriteTimeout = std::chrono::seconds(2);
		constexpr auto        kReadPoll = std::chrono::milliseconds(250);
		constexpr auto        kRetryInitial = std::chrono::milliseconds(1000);
		constexpr auto        kRetryMax = std::chrono::milliseconds(10000);
		constexpr int         kMaxMissedPongs = 2;
		constexpr std::size_t kMaxFieldValue = 128;
		// Deepest object/array nesting accepted from any server JSON.
		constexpr int         kMaxJsonDepth = 16;

		std::string utc_timestamp()
		{
			const auto now = std::chrono::system_clock::now();
			const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
			const auto seconds = std::chrono::system_clock::to_time_t(now);

			std::tm utc{};
#ifdef _WIN32
			gmtime_s(&utc, &seconds);
#else
			gmtime_r(&seconds, &utc);
#endif
			char date[32]{};
			std::strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &utc);
			char stamp[40]{};
			std::snprintf(stamp, sizeof(stamp), "%s.%03dZ", date, static_cast<int>(millis));
			return stamp;
		}

		// Short string member of a parsed JSON object, or empty when missing,
		// not a string or longer than kMaxFieldValue.
		std::string string_field(const nlohmann::json& a_object, const char* a_key)
		{
			if (!a_object.is_object()) {
				return {};
			}
			const auto it = a_object.find(a_key);
			if (it == a_object.end() || !it->is_string() || it->get_ref<const std::string&>().size() > kMaxFieldValue) {
				return {};
			}
			return it->get<std::string>();
		}

		bool valid_client_id(const std::string& a_id)
		{
			return a_id.size() == 32 && std::all_of(a_id.begin(), a_id.end(), [](char c) {
				return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
			});
		}
	}

	std::string escape_controls(std::string_view a_text)
	{
		static constexpr char kHex[] = "0123456789ABCDEF";
		std::string           out;
		out.reserve(a_text.size());
		for (const char ch : a_text) {
			const auto byte = static_cast<unsigned char>(ch);
			if (byte < 0x20 || byte == 0x7F) {
				out += "\\x";
				out += kHex[byte >> 4];
				out += kHex[byte & 0x0F];
			} else {
				out += ch;
			}
		}
		return out;
	}

	nlohmann::json parse_bounded_json(const std::string& a_text)
	{
		// nlohmann's parser keeps its nesting state on the heap, not the call
		// stack; the callback marks input deeper than kMaxJsonDepth and stops
		// such values from being stored, and the whole document is then refused.
		bool       tooDeep = false;
		const auto limit = [&tooDeep](int a_depth, nlohmann::json::parse_event_t a_event, nlohmann::json&) {
			if ((a_event == nlohmann::json::parse_event_t::object_start || a_event == nlohmann::json::parse_event_t::array_start) &&
				a_depth >= kMaxJsonDepth) {
				tooDeep = true;
				return false;
			}
			return true;
		};
		auto doc = nlohmann::json::parse(a_text, limit, false);
		return tooDeep ? nlohmann::json(nlohmann::json::value_t::discarded) : doc;
	}

	Log::Log(const std::filesystem::path& a_path)
	{
		std::error_code ec;
		std::filesystem::create_directories(a_path.parent_path(), ec);
		_file.open(a_path, std::ios::out | std::ios::trunc | std::ios::binary);
	}

	void Log::write(std::string_view a_event, std::string_view a_fields)
	{
		std::string line = utc_timestamp();
		line += " event=";
		line += a_event;
		if (!a_fields.empty()) {
			line += ' ';
			line += a_fields;
		}
		line += '\n';

		std::lock_guard lock(_mutex);
		if (_file.is_open()) {
			_file.write(line.data(), static_cast<std::streamsize>(line.size()));
			_file.flush();
		}
	}

	NotificationClient::NotificationClient(std::string a_url, Log& a_log, std::string a_receivedEvent, RequestHandler* a_requests) :
		_url(std::move(a_url)),
		_log(a_log),
		_receivedEvent(std::move(a_receivedEvent)),
		_requests(a_requests)
	{}

	NotificationClient::~NotificationClient()
	{
		stop();
	}

	bool NotificationClient::start()
	{
		if (_worker.joinable()) {
			return true;
		}

		// Constructing the client only parses the URL; it throws for schemes
		// this build does not support (wss:// without a TLS backend).
		bool valid = false;
		try {
			valid = httplib::ws::WebSocketClient(_url).is_valid();
		} catch (const std::exception&) {
			valid = false;
		}
		if (!valid) {
			_log.write("ws_config_invalid", "url=" + escape_controls(_url) + " reason=only_plain_ws_urls_are_supported");
			return false;
		}

		_stopping = false;
		// std::thread throws std::system_error when the OS cannot create a
		// thread. Report it as a disabled transport instead of letting it
		// escape into the plugin entry point.
		try {
			_worker = std::thread([this]() { run(); });
		} catch (const std::system_error& e) {
			_log.write("ws_worker_start_failed", "code=" + std::to_string(e.code().value()));
			return false;
		}
		_log.write("ws_worker_started", "url=" + escape_controls(_url));
		return true;
	}

	void NotificationClient::stop()
	{
		if (!_worker.joinable()) {
			return;
		}
		{
			std::lock_guard lock(_waitMutex);
			_stopping = true;
		}
		_wake.notify_all();
		_worker.join();
		_log.write("ws_worker_stopped");
	}

	// Worker body: connect, read until failure or stop, then wait with capped
	// exponential backoff and reconnect. The WebSocketClient lives only on
	// this thread, so there is exactly one reader. No game-engine calls.
	void NotificationClient::run()
	{
		auto     retryDelay = kRetryInitial;
		unsigned attempt = 0;

		while (!_stopping) {
			try {
				httplib::ws::WebSocketClient ws(_url);
				ws.set_connection_timeout(kConnectTimeout);
				ws.set_write_timeout(kWriteTimeout);
				// cpp-httplib also applies the read timeout to the HTTP 101
				// handshake, so keep it at the connect bound until upgraded and
				// switch to the short idle poll only for the receive loop.
				ws.set_read_timeout(kConnectTimeout);
				ws.set_websocket_max_missed_pongs(kMaxMissedPongs);

				++attempt;
				_log.write("ws_connecting", "attempt=" + std::to_string(attempt));
				const auto result = ws.connect();
				if (!result) {
					_log.write("ws_connect_failed", "attempt=" + std::to_string(attempt) +
														" error=" + httplib::to_string(result.error()) +
														" http_status=" + std::to_string(result.status()));
				} else {
					_log.write("ws_connected", "attempt=" + std::to_string(attempt));
					retryDelay = kRetryInitial;
					attempt = 0;
					ws.set_read_timeout(kReadPoll);

					std::string frame;
					// client_id from this connection's welcome frame; a new
					// connection starts without one.
					std::string connectionClientId;
					bool        open = true;
					while (open && !_stopping) {
						switch (ws.read(frame)) {
						case httplib::ws::Text:
							{
								// Frames are at most 64 KiB (transport limit) and JSON
								// depth is bounded. Parse failures leave a discarded
								// value and only the raw frame is logged.
								const auto  doc = parse_bounded_json(frame);
								const auto  type = string_field(doc, "type");
								const auto  data = doc.is_object() && type == "notification" ? doc.find("data") : doc.end();
								const auto  hasData = data != doc.end() && data->is_object();
								const auto  probeId = hasData ? string_field(*data, "probe_id") : std::string();
								const auto  clientId = type == "welcome" ? string_field(doc, "client_id") : std::string();
								std::string fields;
								if (!probeId.empty()) {
									fields += "probe_id=" + escape_controls(probeId) + " ";
								}
								if (!clientId.empty()) {
									fields += "client_id=" + escape_controls(clientId) + " ";
								}
								fields += "bytes=" + std::to_string(frame.size()) + " frame=" + escape_controls(frame);
								_log.write(_receivedEvent, fields);

								if (type == "welcome") {
									connectionClientId = valid_client_id(clientId) ? clientId : std::string();
								} else if (hasData && _requests && string_field(*data, "event") == "request.ready") {
									const auto requestId = string_field(*data, "request_id");
									if (!valid_request_id(requestId)) {
										_log.write("request_rejected", "reason=invalid_request_id");
									} else {
										// HTTP and the bounded game capture run here, so
										// WebSocket receipt, and with it detection of a
										// closed socket, waits until this returns. A
										// disconnect is not observed mid-request; the
										// client_id binding and deadline guard the result.
										try {
											_requests->on_request_ready(requestId, connectionClientId);
										} catch (const std::exception& e) {
											_log.write("request_handler_error", "request_id=" + requestId + " what=" + escape_controls(e.what()));
										}
									}
								}
								break;
							}
						case httplib::ws::Binary:
							_log.write("ws_binary_ignored", "bytes=" + std::to_string(frame.size()));
							break;
						case httplib::ws::Timeout:
							// Nothing arrived; frame still holds the previous
							// message and must not be logged again.
							break;
						case httplib::ws::Fail:
						default:
							open = false;
							break;
						}
					}

					if (_stopping) {
						ws.close(httplib::ws::CloseStatus::GoingAway, "client stopping");
						_log.write("ws_closed", "reason=stop");
						break;
					}
					_log.write("ws_disconnected");
				}
			} catch (const std::exception& e) {
				_log.write("ws_worker_error", "what=" + escape_controls(e.what()));
			}

			if (_stopping) {
				break;
			}
			_log.write("ws_retry_wait", "delay_ms=" + std::to_string(retryDelay.count()));
			{
				std::unique_lock lock(_waitMutex);
				_wake.wait_for(lock, retryDelay, [this]() { return _stopping.load(); });
			}
			retryDelay = (std::min)(retryDelay * 2, kRetryMax);
		}
	}
}

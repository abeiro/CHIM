#include "transport.h"

#include <httplib.h>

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

		// Keeps one log line per record: control bytes become \xNN, all other
		// bytes (including UTF-8 sequences) are copied unchanged.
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

		// Best-effort lexical lookup of a top-level-looking "key":"value" pair
		// so log lines can be matched by ID without a JSON parser. Returns an
		// empty string for missing, escaped, non-string or oversized values;
		// the logged raw frame stays authoritative.
		std::string find_string_field(std::string_view a_frame, std::string_view a_key)
		{
			const std::string quoted = "\"" + std::string(a_key) + "\"";
			auto              pos = a_frame.find(quoted);
			if (pos == std::string_view::npos) {
				return {};
			}
			pos += quoted.size();

			const auto skip_space = [&]() {
				while (pos < a_frame.size() && (a_frame[pos] == ' ' || a_frame[pos] == '\t' || a_frame[pos] == '\r' || a_frame[pos] == '\n')) {
					++pos;
				}
			};
			skip_space();
			if (pos >= a_frame.size() || a_frame[pos] != ':') {
				return {};
			}
			++pos;
			skip_space();
			if (pos >= a_frame.size() || a_frame[pos] != '"') {
				return {};
			}
			++pos;

			std::string value;
			while (pos < a_frame.size() && a_frame[pos] != '"') {
				const auto byte = static_cast<unsigned char>(a_frame[pos]);
				if (byte == '\\' || byte < 0x20 || value.size() >= kMaxFieldValue) {
					return {};
				}
				value += a_frame[pos++];
			}
			if (pos >= a_frame.size()) {
				return {};
			}
			return value;
		}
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

	NotificationClient::NotificationClient(std::string a_url, Log& a_log, std::string a_receivedEvent) :
		_url(std::move(a_url)),
		_log(a_log),
		_receivedEvent(std::move(a_receivedEvent))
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
					bool        open = true;
					while (open && !_stopping) {
						switch (ws.read(frame)) {
						case httplib::ws::Text:
							{
								std::string fields;
								const auto  probeId = find_string_field(frame, "probe_id");
								if (!probeId.empty()) {
									fields += "probe_id=" + escape_controls(probeId) + " ";
								}
								const auto clientId = find_string_field(frame, "client_id");
								if (!clientId.empty()) {
									fields += "client_id=" + escape_controls(clientId) + " ";
								}
								fields += "bytes=" + std::to_string(frame.size()) + " frame=" + escape_controls(frame);
								_log.write(_receivedEvent, fields);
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

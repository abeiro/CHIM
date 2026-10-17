#pragma once

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace chim
{
	// Line-oriented diagnostic log. Every line starts with a UTC ISO 8601
	// timestamp with milliseconds and an event name, and is flushed
	// immediately. Safe to call from any thread.
	class Log
	{
	public:
		explicit Log(const std::filesystem::path& a_path);

		[[nodiscard]] bool is_open() const { return _file.is_open(); }

		// Writes "<timestamp> event=<a_event> <a_fields>". a_fields is copied
		// as data; it is never interpreted as a format string.
		void write(std::string_view a_event, std::string_view a_fields = {});

	private:
		std::mutex    _mutex;
		std::ofstream _file;
	};

	// Keeps one log line per record: control bytes become \xNN, all other
	// bytes (including UTF-8 sequences) are copied unchanged.
	std::string escape_controls(std::string_view a_text);

	class RequestHandler;

	// Receives server notifications over a plain ws:// WebSocket on one
	// background worker that owns the connection exclusively (single reader).
	// Every text frame is logged verbatim, then parsed with a real JSON parser:
	// the welcome client_id is kept for the current connection only, and
	// request.ready notifications go to a_requests (if any) on this worker.
	class NotificationClient
	{
	public:
		NotificationClient(std::string a_url, Log& a_log, std::string a_receivedEvent, RequestHandler* a_requests = nullptr);
		~NotificationClient();

		NotificationClient(const NotificationClient&) = delete;
		NotificationClient& operator=(const NotificationClient&) = delete;

		// Validates the URL and starts the worker. Never waits on the network.
		bool start();

		// Signals the worker and joins it. Bounded by the connect, read-poll and
		// close timeouts in transport.cpp. Must not be called under the Windows
		// loader lock (DllMain or static destructors of a DLL).
		void stop();

	private:
		void run();

		std::string             _url;
		Log&                    _log;
		std::string             _receivedEvent;
		RequestHandler*         _requests;
		std::atomic<bool>       _stopping{ false };
		std::mutex              _waitMutex;
		std::condition_variable _wake;
		std::thread             _worker;
	};
}

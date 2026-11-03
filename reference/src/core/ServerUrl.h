// One validated server address from chim.ini: scheme, host, optional port and an optional
// path prefix such as /ChimServer. The connection settings, the request clients and the
// Browser shortcut share this parser, so every address is checked by the same strict rules.
// It has no CommonLibSSE, network or game dependency and never resolves host names.

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace chim {
    // A parsed absolute URL that is safe to connect to or open. Parsing refuses credentials,
    // queries, fragments, escapes, backslashes, controls, dot segments, empty segments and
    // malformed hosts or ports instead of guessing what was meant.
    class ServerUrl {
    public:
        enum class Scheme { HTTP, HTTPS, WS, WSS };

        // Why a URL was refused. Only these fixed codes are logged, never the refused text.
        enum class Problem { NONE, EMPTY, TOO_LONG, UNSAFE_CHARACTER, UNSUPPORTED_SCHEME, CREDENTIALS, QUERY_OR_FRAGMENT, BAD_HOST, BAD_PORT, BAD_PATH };

        static constexpr std::size_t MAX_LENGTH = 512;

        // Parses argText; returns nothing and sets argProblem (when given) for anything outside the supported form.
        static std::optional<ServerUrl> parse(std::string_view argText, Problem* argProblem = nullptr);

        // The fixed log code for a refusal reason.
        static const char* problemCode(Problem argProblem);

        // The parsed scheme, always lower case.
        Scheme scheme() const { return memberScheme; }

        // True for https:// and wss://.
        bool isSecure() const { return memberScheme == Scheme::HTTPS || memberScheme == Scheme::WSS; }

        // True for ws:// and wss://.
        bool isWebSocket() const { return memberScheme == Scheme::WS || memberScheme == Scheme::WSS; }

        // "scheme://host[:port]" with the scheme and host in lower case.
        std::string origin() const;

        // The path prefix without a trailing slash: "" for the server root, otherwise "/a/b".
        const std::string& path() const { return memberPath; }

        // The canonical form of the whole URL, keeping a trailing slash when the input had one.
        std::string text() const;

        // True when the path is "/ws" or ends in a "/ws" segment, the server's WebSocket route.
        bool endsWithWebSocketRoute() const;

        // "http(s)://host[:port]" for this host and port, matching the security of the scheme.
        std::string httpOrigin() const;

        // The HTTP base that request routes are joined below, without a trailing slash. For a WebSocket
        // URL this is the matching http(s) address with the final "/ws" segment removed. Empty for a
        // WebSocket URL with any other path, because no base can be read from it without guessing.
        std::string httpBase() const;

        // The WebSocket endpoint: "/ws" below httpBase() over ws(s), or empty when httpBase() is empty.
        std::string webSocketUrl() const;

        // httpBase() followed by argRoute, which must start with "/"; empty when httpBase() is empty.
        std::string route(std::string_view argRoute) const;

        // Log fields that describe the address without its host or path, e.g. "scheme=http host=ipv4 port=default prefix=1";
        // prefix says whether the base (without a WebSocket "/ws" route) has a path.
        std::string logFields() const;

    private:
        enum class HostKind { NAME, IPV4, IPV6 };

        // Accepts a lower-case host name or dotted IPv4 address; an all-digit last label must be strict IPv4,
        // and a last label of "0x" plus hex digits is refused.
        static bool validHostName(std::string_view argHost, HostKind& argKind);

        // Accepts the text between IPv6 brackets only in RFC 5952 form (letter case aside), without an IPv4 tail and
        // outside the IPv4-mapped range ::ffff:0:0/96.
        static bool validIpv6(std::string_view argAddress);

        // Accepts exactly four decimal parts 0-255 without leading zeros.
        static bool validIpv4(std::string_view argAddress);

        ServerUrl() = default;

        Scheme      memberScheme = Scheme::HTTP;
        HostKind    memberHostKind = HostKind::NAME;
        std::string memberHost;
        std::string memberPort;
        std::string memberPath;
        bool        memberTrailingSlash = false;
    };
}

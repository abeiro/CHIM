// Strict parsing and rebuilding of the server addresses configured in chim.ini. Every refusal
// is a fixed problem code; the refused text is never stored, returned or logged.

#include "core/ServerUrl.h"

#include <algorithm>
#include <vector>

namespace chim {
    namespace {
        // Splits argText on argSeparator, keeping empty parts so they can be refused.
        std::vector<std::string_view> splitParts(std::string_view argText, char argSeparator) {
            std::vector<std::string_view> parts;
            std::size_t start = 0;
            for (;;) {
                const auto end = argText.find(argSeparator, start);
                parts.push_back(argText.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
                if (end == std::string_view::npos) {
                    return parts;
                }
                start = end + 1;
            }
        }

        // True when argText is non-empty and only ASCII digits.
        bool allDigits(std::string_view argText) {
            return !argText.empty() && std::all_of(argText.begin(), argText.end(), [](char c) { return c >= '0' && c <= '9'; });
        }

        // ASCII lower-case copy; the parser has already refused every non-ASCII byte.
        std::string lowerAscii(std::string_view argText) {
            std::string result(argText);
            std::transform(result.begin(), result.end(), result.begin(),
                [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; });
            return result;
        }
    }

    // Checks the whole text first (length, characters, query, fragment), then the scheme, the authority
    // and the path in that order. Each step either fills the result or refuses with one problem code,
    // so a URL is accepted only when every part is in the supported form.
    std::optional<ServerUrl> ServerUrl::parse(std::string_view argText, Problem* argProblem) {
        auto refuse = [argProblem](Problem argReason) {
            if (argProblem) {
                *argProblem = argReason;
            }
            return std::optional<ServerUrl>();
        };
        if (argText.empty()) {
            return refuse(Problem::EMPTY);
        }
        if (argText.size() > MAX_LENGTH) {
            return refuse(Problem::TOO_LONG);
        }
        // Printable ASCII only. Spaces, controls, backslashes and percent escapes are never decoded or guessed at.
        if (!std::all_of(argText.begin(), argText.end(), [](char c) { return c > 0x20 && c < 0x7F && c != '\\' && c != '%'; })) {
            return refuse(Problem::UNSAFE_CHARACTER);
        }
        if (argText.find_first_of("?#") != std::string_view::npos) {
            return refuse(Problem::QUERY_OR_FRAGMENT);
        }

        ServerUrl  url;
        const auto separator = argText.find("://");
        const auto scheme = separator == std::string_view::npos ? std::string() : lowerAscii(argText.substr(0, separator));
        if (scheme == "http") {
            url.memberScheme = Scheme::HTTP;
        } else if (scheme == "https") {
            url.memberScheme = Scheme::HTTPS;
        } else if (scheme == "ws") {
            url.memberScheme = Scheme::WS;
        } else if (scheme == "wss") {
            url.memberScheme = Scheme::WSS;
        } else {
            return refuse(Problem::UNSUPPORTED_SCHEME);
        }

        const auto rest = argText.substr(separator + 3);
        const auto pathStart = rest.find('/');
        const auto authority = rest.substr(0, pathStart);
        const auto path = pathStart == std::string_view::npos ? std::string_view() : rest.substr(pathStart);
        if (authority.find('@') != std::string_view::npos) {
            return refuse(Problem::CREDENTIALS);
        }

        // Host: a bracketed IPv6 literal, or a name/IPv4 address with no more than one colon before the port.
        std::string_view portText;
        bool             hasPort = false;
        if (!authority.empty() && authority.front() == '[') {
            const auto close = authority.find(']');
            if (close == std::string_view::npos || !validIpv6(authority.substr(1, close - 1))) {
                return refuse(Problem::BAD_HOST);
            }
            url.memberHostKind = HostKind::IPV6;
            url.memberHost = lowerAscii(authority.substr(0, close + 1));
            if (close + 1 < authority.size()) {
                if (authority[close + 1] != ':') {
                    return refuse(Problem::BAD_HOST);
                }
                hasPort = true;
                portText = authority.substr(close + 2);
            }
        } else {
            const auto colon = authority.find(':');
            if (colon != std::string_view::npos && authority.find(':', colon + 1) != std::string_view::npos) {
                return refuse(Problem::BAD_HOST); // An IPv6 address must be in brackets.
            }
            url.memberHost = lowerAscii(authority.substr(0, colon));
            if (!validHostName(url.memberHost, url.memberHostKind)) {
                return refuse(Problem::BAD_HOST);
            }
            if (colon != std::string_view::npos) {
                hasPort = true;
                portText = authority.substr(colon + 1);
            }
        }
        if (hasPort) {
            if (!allDigits(portText) || portText.size() > 5 || portText.front() == '0' || std::stoul(std::string(portText)) > 65535) {
                return refuse(Problem::BAD_PORT);
            }
            url.memberPort = std::string(portText);
        }

        // Path: "", "/" or "/segment/..." with one optional trailing slash. Empty, "." and ".." segments are refused,
        // which also refuses "//" anywhere, so the prefix can never step outside or be read two ways.
        auto prefix = path;
        if (!prefix.empty() && prefix.back() == '/') {
            url.memberTrailingSlash = true;
            prefix.remove_suffix(1);
        }
        if (!prefix.empty()) {
            const auto segments = splitParts(prefix.substr(1), '/');
            for (const auto segment : segments) {
                const bool plain = std::all_of(segment.begin(), segment.end(), [](char c) {
                    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
                });
                if (segment.empty() || segment == "." || segment == ".." || !plain) {
                    return refuse(Problem::BAD_PATH);
                }
            }
            url.memberPath = std::string(prefix);
        }
        if (argProblem) {
            *argProblem = Problem::NONE;
        }
        return url;
    }

    // Fixed codes used in config_ignored lines.
    const char* ServerUrl::problemCode(Problem argProblem) {
        switch (argProblem) {
        case Problem::NONE:
            return "none";
        case Problem::EMPTY:
            return "empty";
        case Problem::TOO_LONG:
            return "too_long";
        case Problem::UNSAFE_CHARACTER:
            return "unsafe_character";
        case Problem::UNSUPPORTED_SCHEME:
            return "unsupported_scheme";
        case Problem::CREDENTIALS:
            return "credentials_not_allowed";
        case Problem::QUERY_OR_FRAGMENT:
            return "query_or_fragment_not_allowed";
        case Problem::BAD_HOST:
            return "invalid_host";
        case Problem::BAD_PORT:
            return "invalid_port";
        case Problem::BAD_PATH:
            return "invalid_path";
        }
        return "invalid";
    }

    // Rebuilds the scheme and authority from the validated parts.
    std::string ServerUrl::origin() const {
        static constexpr const char* NAMES[] = { "http://", "https://", "ws://", "wss://" };
        return NAMES[static_cast<int>(memberScheme)] + memberHost + (memberPort.empty() ? "" : ":" + memberPort);
    }

    // The canonical whole URL; the trailing slash is kept so an editor page such as ".../editor/" opens as written.
    std::string ServerUrl::text() const {
        return origin() + memberPath + (memberTrailingSlash ? "/" : "");
    }

    // Compares whole segments, so "/news" is not read as the route.
    bool ServerUrl::endsWithWebSocketRoute() const {
        constexpr std::string_view ROUTE = "/ws";
        return memberPath.size() >= ROUTE.size() && memberPath.compare(memberPath.size() - ROUTE.size(), ROUTE.size(), ROUTE) == 0;
    }

    // The same host and port over http(s); a secure scheme never maps to a plain one.
    std::string ServerUrl::httpOrigin() const {
        return std::string(isSecure() ? "https://" : "http://") + memberHost + (memberPort.empty() ? "" : ":" + memberPort);
    }

    // An HTTP URL is its own base. A WebSocket URL maps to the same host and port over http(s) only when its path
    // ends in the server's "/ws" route; the prefix in front of that route is kept exactly, including its case.
    std::string ServerUrl::httpBase() const {
        if (!isWebSocket()) {
            return httpOrigin() + memberPath;
        }
        if (!endsWithWebSocketRoute()) {
            return {};
        }
        return httpOrigin() + memberPath.substr(0, memberPath.size() - 3);
    }

    // Built from httpBase(), so both endpoint forms of one server give the same canonical WebSocket URL.
    std::string ServerUrl::webSocketUrl() const {
        const auto base = httpBase();
        if (base.empty()) {
            return {};
        }
        return std::string(isSecure() ? "wss://" : "ws://") + memberHost + (memberPort.empty() ? "" : ":" + memberPort)
               + base.substr(httpOrigin().size()) + "/ws";
    }

    // Joins a fixed route below the HTTP base once, so a path prefix is never lost or repeated.
    std::string ServerUrl::route(std::string_view argRoute) const {
        const auto base = httpBase();
        return base.empty() ? std::string() : base + std::string(argRoute);
    }

    // Describes only the shape of the address, so logs never carry a host, path or anything a user typed. The prefix
    // flag describes the base, so the "/ws" route of a WebSocket URL is not counted as a prefix.
    std::string ServerUrl::logFields() const {
        static constexpr const char* SCHEMES[] = { "http", "https", "ws", "wss" };
        const char* host = "name";
        if (memberHostKind == HostKind::IPV4) {
            host = "ipv4";
        } else if (memberHostKind == HostKind::IPV6) {
            host = "ipv6";
        }
        return std::string("scheme=") + SCHEMES[static_cast<int>(memberScheme)] + " host=" + host +
               " port=" + (memberPort.empty() ? "default" : "explicit") + " prefix=" + ((isWebSocket() ? memberPath.size() > 3 : !memberPath.empty()) ? "1" : "0");
    }

    // Labels are 1-63 letters, digits or hyphens, not starting or ending with a hyphen, at most 253 characters in
    // total. A name whose last label is all digits is read as IPv4 and must be exact, so shortened, octal or
    // hexadecimal number forms are refused rather than interpreted differently by different libraries. A last label of
    // "0x" and zero or more hex digits is refused too, because browsers read it as a number and rewrite the host.
    bool ServerUrl::validHostName(std::string_view argHost, HostKind& argKind) {
        if (argHost.empty() || argHost.size() > 253) {
            return false;
        }
        const auto labels = splitParts(argHost, '.');
        if (allDigits(labels.back())) {
            argKind = HostKind::IPV4;
            return validIpv4(argHost);
        }
        const auto last = labels.back();
        if (last.size() >= 2 && last.substr(0, 2) == "0x" &&
            std::all_of(last.begin() + 2, last.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })) {
            return false;
        }
        argKind = HostKind::NAME;
        return std::all_of(labels.begin(), labels.end(), [](std::string_view argLabel) {
            return !argLabel.empty() && argLabel.size() <= 63 && argLabel.front() != '-' && argLabel.back() != '-' &&
                   std::all_of(argLabel.begin(), argLabel.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
        });
    }

    // Reads up to eight hex groups around at most one "::", then rebuilds the RFC 5952 text: lower case, no leading
    // zeros, and the longest run of two or more zero groups (the first on a tie) written as "::". The address is
    // accepted only when the input already is that text, so the Host header the client sends is the same one browsers
    // and the server produce. Embedded IPv4 tails, zone identifiers and the IPv4-mapped range ::ffff:0:0/96 are
    // refused.
    bool ServerUrl::validIpv6(std::string_view argAddress) {
        if (argAddress.empty() || argAddress.size() > 39) {
            return false;
        }
        const auto gap = argAddress.find("::");
        if (gap != std::string_view::npos && argAddress.find("::", gap + 1) != std::string_view::npos) {
            return false;
        }
        // Parses one side of the "::" into argGroups; an empty side has no groups.
        auto readSide = [](std::string_view argSide, std::vector<unsigned>& argGroups) {
            if (argSide.empty()) {
                return true;
            }
            for (const auto part : splitParts(argSide, ':')) {
                const bool hex = !part.empty() && part.size() <= 4 && std::all_of(part.begin(), part.end(), [](char c) {
                    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
                });
                if (!hex) {
                    return false;
                }
                argGroups.push_back(static_cast<unsigned>(std::stoul(std::string(part), nullptr, 16)));
            }
            return true;
        };
        std::vector<unsigned> head;
        std::vector<unsigned> tail;
        if (gap == std::string_view::npos) {
            if (!readSide(argAddress, head) || head.size() != 8) {
                return false;
            }
        } else if (!readSide(argAddress.substr(0, gap), head) || !readSide(argAddress.substr(gap + 2), tail) || head.size() + tail.size() > 7) {
            return false;
        }
        std::vector<unsigned> groups(head);
        groups.resize(8 - tail.size(), 0);
        groups.insert(groups.end(), tail.begin(), tail.end());
        // IPv4-mapped ::ffff:0:0/96 is refused outright: the server spells it with a dotted tail while browsers keep
        // hex, so no single Host value would match on both sides.
        if (std::all_of(groups.begin(), groups.begin() + 5, [](unsigned argGroup) { return argGroup == 0; }) && groups[5] == 0xFFFF) {
            return false;
        }

        std::size_t bestStart = 0;
        std::size_t bestLength = 0;
        for (std::size_t i = 0; i < groups.size();) {
            std::size_t length = 0;
            while (i + length < groups.size() && groups[i + length] == 0) {
                ++length;
            }
            if (length > bestLength) {
                bestStart = i;
                bestLength = length;
            }
            i += length == 0 ? 1 : length;
        }
        if (bestLength < 2) {
            bestLength = 0;
        }
        static constexpr char DIGITS[] = "0123456789abcdef";
        std::string canonical;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            if (bestLength != 0 && i == bestStart) {
                canonical += "::";
                i += bestLength - 1;
                continue;
            }
            if (!canonical.empty() && canonical.back() != ':') {
                canonical += ':';
            }
            bool started = false;
            for (int shift = 12; shift >= 0; shift -= 4) {
                const unsigned digit = (groups[i] >> shift) & 0xF;
                if (started || digit != 0 || shift == 0) {
                    canonical += DIGITS[digit];
                    started = true;
                }
            }
        }
        return canonical == lowerAscii(argAddress);
    }

    // Exactly four parts of one to three digits, each 0-255, and "0" is the only part allowed to start with zero.
    bool ServerUrl::validIpv4(std::string_view argAddress) {
        const auto parts = splitParts(argAddress, '.');
        return parts.size() == 4 && std::all_of(parts.begin(), parts.end(), [](std::string_view argPart) {
            return allDigits(argPart) && argPart.size() <= 3 && (argPart.size() == 1 || argPart.front() != '0') &&
                   std::stoul(std::string(argPart)) <= 255;
        });
    }
}

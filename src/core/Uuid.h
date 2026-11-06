// Random identifiers (UUID version 4) for the playthrough, conversations and other plugin-made IDs.

#pragma once

#include <cstddef>
#include <cstdint>
#include <format>
#include <random>
#include <string>
#include <string_view>

namespace chim {
    // Creates random UUIDs. Safe from any thread: each call uses its own generator.
    class Uuid {
    public:
        // A random version 4 UUID in lowercase text: 122 random bits with the version (4) and variant
        // (10xx) bits set, as RFC 9562 describes.
        static std::string random() {
            std::random_device                           device;
            std::mt19937_64                              generator((static_cast<std::uint64_t>(device()) << 32) ^ device());
            std::uniform_int_distribution<std::uint64_t> distribution;
            const auto high = (distribution(generator) & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
            const auto low = (distribution(generator) & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
            return std::format("{:08x}-{:04x}-{:04x}-{:04x}-{:012x}", high >> 32, (high >> 16) & 0xFFFF, high & 0xFFFF, low >> 48,
                low & 0xFFFFFFFFFFFFULL);
        }

        // True when argText has the lowercase 8-4-4-4-12 hex form random() writes. Used to check IDs the
        // server echoes back before they are compared with the ones the plugin made.
        static bool isValid(std::string_view argText) {
            if (argText.size() != 36) {
                return false;
            }
            for (std::size_t index = 0; index < argText.size(); ++index) {
                const char character = argText[index];
                const bool dash = index == 8 || index == 13 || index == 18 || index == 23;
                if (dash ? character != '-' : !((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f'))) {
                    return false;
                }
            }
            return true;
        }
    };
}

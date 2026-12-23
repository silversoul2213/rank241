#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace rank241 {

// A versioned identity check for local, reproducible artifacts.
class Fingerprint {
public:
    void byte(std::uint8_t value) noexcept {
        hash_ ^= value;
        hash_ *= 1099511628211ULL;
    }

    void integer(std::uint64_t value) noexcept {
        for (unsigned shift = 0; shift < 64; shift += 8) {
            byte(static_cast<std::uint8_t>(value >> shift));
        }
    }

    void text(std::string_view value) noexcept {
        integer(value.size());
        for (const char character : value) {
            byte(static_cast<std::uint8_t>(character));
        }
    }

    [[nodiscard]] std::string hex() const {
        constexpr std::string_view digits = "0123456789abcdef";
        std::string result(16, '0');
        for (std::size_t i = 0; i < result.size(); ++i) {
            result[result.size() - i - 1] = digits[(hash_ >> (4 * i)) & 0xf];
        }
        return result;
    }

private:
    std::uint64_t hash_ = 14695981039346656037ULL;
};

} // namespace rank241

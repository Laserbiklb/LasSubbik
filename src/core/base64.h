#pragma once
// Двоичные данные внутри JSON
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

namespace core {

inline constexpr char kLetters64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
inline std::string toText64(std::string_view raw) {
    std::string r;
    r.reserve((raw.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < raw.size(); i += 3) {
        std::uint32_t x = 0;
        for (std::size_t k = 0; k < 3; ++k) x = x << 8 | (i + k < raw.size() ? std::uint8_t(raw[i + k]) : 0u);
        for (std::size_t k = 0; k < 4; ++k) r += i + k > raw.size() ? '=' : kLetters64[x >> (18 - 6 * k) & 63];
    }
    return r;
}
inline std::optional<std::string> fromText64(std::string_view t) {
    std::string raw;
    raw.reserve(t.size() / 4 * 3);
    std::uint32_t x = 0;
    int bits = 0;
    for (const char c : t) {
        if (c == '=') break;
        const char *at = c ? std::strchr(kLetters64, c) : nullptr;
        if (!at) return {};
        x = x << 6 | std::uint32_t(at - kLetters64);
        if ((bits += 6) >= 8) { bits -= 8; raw += char(x >> bits & 255); }
    }
    return raw;
}

}  // namespace core

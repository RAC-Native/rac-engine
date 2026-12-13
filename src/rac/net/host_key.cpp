// rac::net's host key as text (host_key.h).
#include "host_key.h"

namespace rac::net {

namespace {
constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
}

std::string format_host_key(const HostKey& key) {
    std::string s;
    uint32_t v = 0;
    int bits = 0;
    for (const uint8_t b : key) {
        v = (v << 8) | b;
        for (bits += 8; bits >= 6; bits -= 6) s += kDigits[(v >> (bits - 6)) & 63];
    }
    s += kDigits[(v << (6 - bits)) & 63];  // 256 bits: four are left
    return s;
}

bool parse_host_key(std::string_view text, HostKey& out) {
    if (text.size() != kHostKeyTextSize) return false;
    HostKey key;
    uint32_t v = 0;
    int bits = 0;
    size_t n = 0;
    for (const char c : text) {
        const size_t digit = kDigits.find(c);
        if (digit == std::string_view::npos) return false;
        v = (v << 6) | static_cast<uint32_t>(digit);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            key[n++] = static_cast<uint8_t>(v >> bits);
        }
    }
    if (v & 3) return false;  // the two bits past the key: one text per key
    out = key;
    return true;
}

}  // namespace rac::net

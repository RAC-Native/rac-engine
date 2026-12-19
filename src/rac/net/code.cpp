// rac::net's session codes (code.h).
#include "code.h"

namespace rac::net {

namespace {
constexpr char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

int digit(char c) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (c == 'I' || c == 'L') return 1;
    if (c == 'O') return 0;
    for (int i = 0; i < 32; ++i)
        if (kAlphabet[i] == c) return i;
    return -1;
}

bool relay_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':' ||
           c == '[' || c == ']' || c == '_';
}
}  // namespace

std::string format_code(uint32_t session, std::string_view relay, const HostKey* key) {
    const uint64_t v = (static_cast<uint64_t>(kCodeVersion) << 32) | session;
    std::string s;
    for (int i = 6; i >= 0; --i) {
        s += kAlphabet[(v >> (5 * i)) & 31];
        if (i == 3) s += '-';
    }
    if (!relay.empty()) {
        s += '@';
        s += relay;
    }
    if (key) s += '#' + format_host_key(*key);
    return s;
}

bool parse_code(std::string_view text, SessionCode& out) {
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    std::optional<HostKey> key;
    if (const size_t hash = text.find('#'); hash != std::string_view::npos) {
        if (!parse_host_key(text.substr(hash + 1), key.emplace())) return false;
        text = text.substr(0, hash);
    }
    std::string_view code = text, relay;
    const size_t at = text.find('@');
    if (at != std::string_view::npos) {
        code = text.substr(0, at);
        relay = text.substr(at + 1);
        while (!relay.empty() && relay.front() == ' ') relay.remove_prefix(1);
        while (!relay.empty() && relay.back() == ' ') relay.remove_suffix(1);
        if (relay.empty()) return false;
        for (char c : relay)
            if (!relay_char(c)) return false;
    }
    uint64_t v = 0;
    int n = 0;
    for (char c : code) {
        if (c == '-' || c == ' ') continue;
        const int d = digit(c);
        if (d < 0 || ++n > 7) return false;
        v = (v << 5) | static_cast<uint64_t>(d);
    }
    if (n != 7) return false;
    out.session = static_cast<uint32_t>(v);
    out.version = static_cast<uint8_t>(v >> 32);
    out.relay.assign(relay);
    out.key = key;
    return true;
}

}  // namespace rac::net

#pragma once
// rac/net/code.h - the session code players exchange (docs/online-ui.md, "Join with code"): a relay's 32-bit session
// number as 7 characters of Crockford base32 in two groups, "K7QM-2XA", and optionally the relay that issued it,
// "K7QM-2XA@relay.example.org:47110" (none: the build's default relay). The 7 characters hold 35 bits: the session and a
// 3-bit code format version (kCodeVersion), so a later format is told apart instead of misread. Parsing is case-free,
// ignores '-' and spaces, and reads I and L as 1, O as 0 (Crockford's rules).
#include <cstdint>
#include <string>
#include <string_view>

namespace rac::net {

inline constexpr uint8_t kCodeVersion = 0;
inline constexpr uint16_t kDefaultRelayPort = 47110;
inline constexpr uint16_t kDefaultHostPort = 47100;

struct SessionCode {
    uint32_t session = 0;
    uint8_t version = 0;  // the code's format: only kCodeVersion is joinable by this build
    std::string relay;    // "host[:port]"; empty: the default relay
};

// relay: empty for the default relay
std::string format_code(uint32_t session, std::string_view relay = {});
// false: not a code (wrong length, a character outside the alphabet, an empty or malformed relay part)
bool parse_code(std::string_view text, SessionCode& out);

}  // namespace rac::net

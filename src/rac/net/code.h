#pragma once
// rac/net/code.h - the session code players exchange (docs/online-ui.md, "Join with code"): a relay's 32-bit session
// number as 7 characters of Crockford base32 in two groups, "K7QM-2XA", and optionally the relay that issued it,
// "K7QM-2XA@relay.example.org:47110" (none: the build's default relay). A code that is copied rather than read aloud can end
// with "#" and the host's key (host_key.h): then only that host is accepted, whoever runs the relay. The 7 characters hold
// 35 bits: the session and a 3-bit code format version (kCodeVersion), so a later format is told apart instead of misread.
// Parsing is case-free (but not the key), ignores '-' and spaces, and reads I and L as 1, O as 0 (Crockford's rules).
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "host_key.h"

namespace rac::net {

inline constexpr uint8_t kCodeVersion = 0;
inline constexpr uint16_t kDefaultRelayPort = 47110;
inline constexpr uint16_t kDefaultHostPort = 47100;

struct SessionCode {
    uint32_t session = 0;
    uint8_t version = 0;  // the code's format: only kCodeVersion is joinable by this build
    std::string relay;    // "host[:port]"; empty: the default relay
    std::optional<HostKey> key;
};

// relay: empty for the default relay
std::string format_code(uint32_t session, std::string_view relay = {}, const HostKey* key = nullptr);
// false: not a code (wrong length, a character outside the alphabet, an empty or malformed relay or key)
bool parse_code(std::string_view text, SessionCode& out);

}  // namespace rac::net

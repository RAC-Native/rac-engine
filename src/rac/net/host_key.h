#pragma once
// rac/net/host_key.h - a host's public key (docs/online.md 9.27), and the 43 characters that carry it in a session code and on a
// network directory: base64url without padding. A guest that has it accepts only the host that holds the secret half.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace rac::net {

using HostKey = std::array<uint8_t, 32>;
inline constexpr size_t kHostKeyTextSize = 43;

std::string format_host_key(const HostKey& key);
bool parse_host_key(std::string_view text, HostKey& out);  // false: not a key, out untouched

}  // namespace rac::net

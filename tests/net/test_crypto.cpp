// rac/net/crypto.h: the OS's random bytes; both sides derive the same two keys; a sealed packet opens with its key and
// counter only, and any change to it, its associated data or its counter is refused.
#include <rac/net/crypto.h>

#include <cstring>
#include <vector>

#include "check.h"

using namespace rac::net::crypto;

int main() {
    uint8_t a[32] = {}, b[32] = {};
    CHECK(random_bytes(a, sizeof a) && random_bytes(b, sizeof b));
    CHECK(std::memcmp(a, b, 32) != 0);

    KeyPair client, server;
    make_keypair(client, a);
    make_keypair(server, b);
    uint8_t c2s_c[32], s2c_c[32], c2s_s[32], s2c_s[32];
    CHECK(derive_keys(client.secret, server.pub, client.pub, server.pub, 77, c2s_c, s2c_c));
    CHECK(derive_keys(server.secret, client.pub, client.pub, server.pub, 77, c2s_s, s2c_s));
    CHECK(std::memcmp(c2s_c, c2s_s, 32) == 0 && std::memcmp(s2c_c, s2c_s, 32) == 0);
    CHECK(std::memcmp(c2s_c, s2c_c, 32) != 0);
    uint8_t other[32];
    CHECK(derive_keys(client.secret, server.pub, client.pub, server.pub, 78, other, s2c_c));
    CHECK(std::memcmp(other, c2s_c, 32) != 0);  // (another nonce, other keys)
    const uint8_t zero_point[32] = {};
    CHECK(!derive_keys(client.secret, zero_point, client.pub, zero_point, 1, other, other));  // (a low-order point)

    const uint8_t ad[5] = {1, 2, 3, 4, 5};
    const char text[] = "the inputs of frame 1200";
    std::vector<uint8_t> sealed(sizeof text + kMacSize), opened(sizeof text);
    seal(c2s_c, 9, ad, sizeof ad, reinterpret_cast<const uint8_t*>(text), sizeof text, sealed.data());
    CHECK(std::memcmp(sealed.data(), text, sizeof text) != 0);
    CHECK(open(c2s_s, 9, ad, sizeof ad, sealed.data(), sizeof text, opened.data()));
    CHECK(std::memcmp(opened.data(), text, sizeof text) == 0);
    CHECK(!open(c2s_s, 10, ad, sizeof ad, sealed.data(), sizeof text, opened.data()));      // another counter
    CHECK(!open(s2c_s, 9, ad, sizeof ad, sealed.data(), sizeof text, opened.data()));       // the other direction's key
    const uint8_t ad2[5] = {1, 2, 3, 4, 6};
    CHECK(!open(c2s_s, 9, ad2, sizeof ad2, sealed.data(), sizeof text, opened.data()));     // the header changed
    for (size_t i = 0; i < sealed.size(); ++i) {                                            // any bit of it changed
        sealed[i] ^= 0x10;
        CHECK(!open(c2s_s, 9, ad, sizeof ad, sealed.data(), sizeof text, opened.data()));
        sealed[i] ^= 0x10;
    }
    return finish("net_crypto");
}

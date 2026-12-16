#pragma once
// rac/net/crypto.h - what rac::net's encryption needs (docs/online.md section 9.10), over Monocypher 4.0.2
// (third_party/monocypher): the OS's random bytes, X25519 key pairs, the two keys of a connection from its key exchange
// (BLAKE2b), and XChaCha20-Poly1305 for each packet. Only the Endpoint uses it.
#include <cstddef>
#include <cstdint>

namespace rac::net::crypto {

inline constexpr size_t kKeySize = 32;
inline constexpr size_t kMacSize = 16;

// the OS's cryptographic random source (getrandom / arc4random_buf / BCryptGenRandom); false if it failed
bool random_bytes(void* out, size_t size);

struct KeyPair {
    uint8_t secret[kKeySize];
    uint8_t pub[kKeySize];
};
// from 32 random bytes (the secret)
void make_keypair(KeyPair& k, const uint8_t secret[kKeySize]);

// The connection's keys: client_to_server and server_to_client = BLAKE2b-512 keyed by the X25519 shared secret, of a label,
// both public keys and the client's nonce. false when the shared secret is all zeros (a peer that sent a low-order point).
bool derive_keys(const uint8_t my_secret[kKeySize], const uint8_t their_pub[kKeySize], const uint8_t client_pub[kKeySize],
                 const uint8_t server_pub[kKeySize], uint64_t nonce, uint8_t client_to_server[kKeySize],
                 uint8_t server_to_client[kKeySize]);

// What a host shows to prove it holds the secret half of its key (online.md 9.27): BLAKE2b-256 keyed by the X25519 of that key and
// the guest's handshake key, of the handshake (data). The same on both sides. false: a low-order point, as derive_keys
inline constexpr size_t kProofSize = 32;
bool host_proof(const uint8_t my_secret[kKeySize], const uint8_t their_pub[kKeySize], const uint8_t* data, size_t size,
                uint8_t out[kProofSize]);
bool same(const uint8_t* a, const uint8_t* b);  // two proofs or keys, 32 bytes, in constant time

// XChaCha20-Poly1305 with the nonce made from counter (one direction's key never sees a counter twice). out holds size
// bytes then the 16-byte MAC.
void seal(const uint8_t key[kKeySize], uint64_t counter, const uint8_t* ad, size_t ad_size, const uint8_t* plain,
          size_t size, uint8_t* out);
// in: size bytes of cipher text then the MAC; false (out untouched) when it is not authentic
bool open(const uint8_t key[kKeySize], uint64_t counter, const uint8_t* ad, size_t ad_size, const uint8_t* in,
          size_t size, uint8_t* out);

void wipe(void* p, size_t size);

}  // namespace rac::net::crypto

// rac/net/crypto.h over Monocypher.
#include "crypto.h"

#include <cstring>

#include "../../../third_party/monocypher/monocypher.h"

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <bcrypt.h>
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__)
#  include <stdlib.h>  // arc4random_buf
#elif defined(__WIIU__)
#  include <coreinit/core.h>
#  include <coreinit/thread.h>
#  include <coreinit/time.h>
#  include <mutex>
#else
#  include <sys/random.h>
#  include <cerrno>
#endif

namespace rac::net::crypto {

bool random_bytes(void* out, size_t size) {
#if defined(_WIN32)
    return BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__)
    arc4random_buf(out, size);
    return true;
#elif defined(__WIIU__)
    // (wut offers no system random source: a pool seeded once from the timer's jitter - thousands of readings of the CPU's
    // tick counter around short sleeps on the three cores' scheduler -, then BLAKE2b of the pool, a counter and the time for
    // each 64 bytes, the pool hashed forward after each call. Weaker than an OS's generator; enough for a game's session keys)
    static std::mutex lock;
    static uint8_t pool[64];
    static bool seeded = false;
    static uint64_t counter = 0;
    std::lock_guard<std::mutex> hold(lock);
    if (!seeded) {
        crypto_blake2b_ctx c;
        crypto_blake2b_init(&c, sizeof pool);
        for (int round = 0; round < 64; ++round) {
            for (int i = 0; i < 256; ++i) {
                const OSTick t = OSGetTick();
                crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(&t), sizeof t);
            }
            const OSTime now = OSGetSystemTime();
            crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(&now), sizeof now);
            OSSleepTicks(OSMicrosecondsToTicks(round % 7 + 1));
        }
        const uintptr_t where[2] = {reinterpret_cast<uintptr_t>(&c), reinterpret_cast<uintptr_t>(OSGetCurrentThread())};
        crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(where), sizeof where);
        crypto_blake2b_final(&c, pool);
        seeded = true;
    }
    auto* p = static_cast<uint8_t*>(out);
    while (size > 0) {
        uint8_t block[64];
        crypto_blake2b_ctx c;
        crypto_blake2b_init(&c, sizeof block);
        crypto_blake2b_update(&c, pool, sizeof pool);
        ++counter;
        const OSTime now = OSGetSystemTime();
        crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(&counter), sizeof counter);
        crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(&now), sizeof now);
        crypto_blake2b_final(&c, block);
        const size_t n = size < sizeof block ? size : sizeof block;
        std::memcpy(p, block, n);
        p += n;
        size -= n;
    }
    crypto_blake2b(pool, sizeof pool, pool, sizeof pool);  // (forward: the bytes given out cannot be found from a later pool)
    return true;
#else
    auto* p = static_cast<uint8_t*>(out);
    while (size > 0) {
        const ssize_t n = getrandom(p, size, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        p += n;
        size -= static_cast<size_t>(n);
    }
    return true;
#endif
}

void make_keypair(KeyPair& k, const uint8_t secret[kKeySize]) {
    std::memcpy(k.secret, secret, kKeySize);
    crypto_x25519_public_key(k.pub, k.secret);
}

namespace {
bool shared_secret(uint8_t shared[kKeySize], const uint8_t my_secret[kKeySize], const uint8_t their_pub[kKeySize]) {
    crypto_x25519(shared, my_secret, their_pub);
    uint8_t any = 0;
    for (size_t i = 0; i < kKeySize; ++i) any |= shared[i];
    return any != 0;
}
}  // namespace

bool host_proof(const uint8_t my_secret[kKeySize], const uint8_t their_pub[kKeySize], const uint8_t* data, size_t size,
                uint8_t out[kProofSize]) {
    uint8_t shared[kKeySize];
    if (!shared_secret(shared, my_secret, their_pub)) return false;
    crypto_blake2b_keyed(out, kProofSize, shared, sizeof shared, data, size);
    crypto_wipe(shared, sizeof shared);
    return true;
}

bool same(const uint8_t* a, const uint8_t* b) { return crypto_verify32(a, b) == 0; }

bool derive_keys(const uint8_t my_secret[kKeySize], const uint8_t their_pub[kKeySize], const uint8_t client_pub[kKeySize],
                 const uint8_t server_pub[kKeySize], uint64_t nonce, uint8_t client_to_server[kKeySize],
                 uint8_t server_to_client[kKeySize]) {
    uint8_t shared[kKeySize];
    if (!shared_secret(shared, my_secret, their_pub)) return false;
    static const char kLabel[] = "rac::net 1 keys";
    uint8_t msg[sizeof kLabel + 2 * kKeySize + 8];
    size_t at = 0;
    std::memcpy(msg + at, kLabel, sizeof kLabel);
    at += sizeof kLabel;
    std::memcpy(msg + at, client_pub, kKeySize);
    at += kKeySize;
    std::memcpy(msg + at, server_pub, kKeySize);
    at += kKeySize;
    for (int i = 0; i < 8; ++i) msg[at + i] = static_cast<uint8_t>(nonce >> (8 * i));
    uint8_t out[2 * kKeySize];
    crypto_blake2b_keyed(out, sizeof out, shared, sizeof shared, msg, sizeof msg);
    std::memcpy(client_to_server, out, kKeySize);
    std::memcpy(server_to_client, out + kKeySize, kKeySize);
    crypto_wipe(shared, sizeof shared);
    crypto_wipe(out, sizeof out);
    return true;
}

namespace {
void make_nonce(uint64_t counter, uint8_t nonce[24]) {
    std::memset(nonce, 0, 24);
    for (int i = 0; i < 8; ++i) nonce[i] = static_cast<uint8_t>(counter >> (8 * i));
}
}  // namespace

void seal(const uint8_t key[kKeySize], uint64_t counter, const uint8_t* ad, size_t ad_size, const uint8_t* plain,
          size_t size, uint8_t* out) {
    uint8_t nonce[24];
    make_nonce(counter, nonce);
    crypto_aead_lock(out, out + size, key, nonce, ad, ad_size, plain, size);
}

bool open(const uint8_t key[kKeySize], uint64_t counter, const uint8_t* ad, size_t ad_size, const uint8_t* in, size_t size,
          uint8_t* out) {
    uint8_t nonce[24];
    make_nonce(counter, nonce);
    return crypto_aead_unlock(out, in + size, key, nonce, ad, ad_size, in, size) == 0;
}

void wipe(void* p, size_t size) { crypto_wipe(p, size); }

}  // namespace rac::net::crypto

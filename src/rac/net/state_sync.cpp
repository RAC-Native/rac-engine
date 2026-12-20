// rac::net's page state (state_sync.h; docs/online.md 9.23).
#include "state_sync.h"

#include <algorithm>
#include <cstring>

#include "state_pack.h"
#include "wire.h"

namespace rac::net {

uint64_t state_page_hash(const uint8_t* p) {
    uint64_t a = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < kStatePage; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
#if defined(__WIIU__)
        w = __builtin_bswap64(w);  // (the words as a little-endian machine reads them: the same hash as a PC's for the same page)
#endif
        a = (a ^ w) * 0x100000001b3ull;
        a ^= a >> 29;
    }
    return a;
}

uint64_t state_hash(const StateSource& s) {
    if (s.flush) s.flush();
    uint64_t h = kStateHashSeed;
    for (uint32_t p = 0; p < s.pages; ++p) h = state_hash_step(h, state_page_hash(s.page(p)));
    return h;
}

void state_page_hashes(const StateSource& s, std::vector<uint8_t>& out) {
    if (s.flush) s.flush();
    out.reserve(out.size() + 4 + static_cast<size_t>(s.pages) * 8);
    Writer w(out);
    w.u32(s.pages);
    for (uint32_t p = 0; p < s.pages; ++p) w.u64(state_page_hash(s.page(p)));
}

std::vector<uint32_t> state_pages_differing(const StateSource& s, const uint8_t* hashes, size_t size, uint32_t n) {
    std::vector<uint32_t> differ;
    const uint32_t m = static_cast<uint32_t>(std::min<size_t>(size / 8, std::min(n, s.pages)));
    Reader r(hashes, static_cast<size_t>(m) * 8);
    for (uint32_t p = 0; p < m; ++p)
        if (r.u64() != state_page_hash(s.page(p))) differ.push_back(p);
    return differ;
}

std::vector<uint8_t> state_pages_block(const StateSource& s, const std::vector<uint32_t>& pages, size_t at, uint32_t per_block) {
    const uint32_t k = at < pages.size() ? static_cast<uint32_t>(std::min<size_t>(per_block, pages.size() - at)) : 0;
    std::vector<uint8_t> body;
    body.reserve(4 + static_cast<size_t>(k) * (4 + kStatePage));
    Writer w(body);
    w.u32(k);
    for (uint32_t i = 0; i < k; ++i) {
        w.u32(pages[at + i]);
        w.bytes(s.page(pages[at + i]), kStatePage);
    }
    return body;
}

std::vector<uint8_t> state_pages_block_packed(const StateSource& s, const std::vector<uint32_t>& pages, size_t at, uint32_t per_block) {
    const uint32_t k = at < pages.size() ? static_cast<uint32_t>(std::min<size_t>(per_block, pages.size() - at)) : 0;
    std::vector<uint8_t> body, one;
    body.reserve(4 + static_cast<size_t>(k) * 1024);
    Writer w(body);
    w.u32(k | kStatePackedBlock);
    for (uint32_t i = 0; i < k; ++i) {
        const uint8_t* p = s.page(pages[at + i]);
        one.clear();
        state_pack(p, kStatePage, one);
        const bool raw = one.size() >= kStatePage;
        w.u32(pages[at + i]);
        w.u32(static_cast<uint32_t>(raw ? kStatePage : one.size()));
        if (raw) w.bytes(p, kStatePage);
        else w.bytes(one.data(), one.size());
    }
    return body;
}

uint32_t state_pages_apply(const StateSource& s, const uint8_t* block, size_t size) {
    if (size < 4) return 0;
    Reader r(block, size);
    uint32_t k = r.u32();
    uint32_t applied = 0;
    if ((k & kStatePackedBlock) != 0) {
        k &= ~kStatePackedBlock;
        uint8_t page[kStatePage];
        for (uint32_t i = 0; i < k && r.left() >= 8; ++i) {
            const uint32_t p = r.u32(), n = r.u32();
            if (n > r.left()) break;
            const uint8_t* bytes = r.take(n);
            if (p < s.pages) {
                if (n == kStatePage) std::memcpy(s.page(p), bytes, kStatePage);
                else if (state_unpack(bytes, n, page, kStatePage)) std::memcpy(s.page(p), page, kStatePage);
            }
            ++applied;
        }
        return applied;
    }
    for (uint32_t i = 0; i < k && r.left() >= 4 + kStatePage; ++i) {
        const uint32_t p = r.u32();
        const uint8_t* bytes = r.take(kStatePage);
        if (p < s.pages) std::memcpy(s.page(p), bytes, kStatePage);
        ++applied;
    }
    return applied;
}

}  // namespace rac::net

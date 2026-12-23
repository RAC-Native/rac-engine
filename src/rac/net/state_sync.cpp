// rac::net's page state (state_sync.h; docs/online.md 9.23).
#include "state_sync.h"

#include <algorithm>
#include <cstring>

#include "state_pack.h"
#include "wire.h"

namespace rac::net {

#if defined(__WIIU__)
namespace {
// (a page between EE memory's host-native words, RAC_PS2_EE_WORDS_BE, and the wire's bytes: the PS2's, a PC's memory as it is)
void swap_words(uint8_t* dst, const uint8_t* src) {
    for (size_t i = 0; i < kStatePage; i += 4) {
        dst[i] = src[i + 3];
        dst[i + 1] = src[i + 2];
        dst[i + 2] = src[i + 1];
        dst[i + 3] = src[i];
    }
}
}  // namespace
#endif

uint64_t state_page_hash(const uint8_t* p) {
    uint64_t a = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < kStatePage; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
#if defined(__WIIU__)
        // (EE memory there is host-native 32-bit words, RAC_PS2_EE_WORDS_BE: the PS2's doubleword (w0, w1) read as a PC reads it,
        // w0 the low half - the same hash as a PC's for the same state)
        w = (w << 32) | (w >> 32);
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
#if defined(__WIIU__)
        uint8_t wire[kStatePage];
        swap_words(wire, s.page(pages[at + i]));
        w.bytes(wire, kStatePage);
#else
        w.bytes(s.page(pages[at + i]), kStatePage);
#endif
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
#if defined(__WIIU__)
        uint8_t wire[kStatePage];
        swap_words(wire, s.page(pages[at + i]));
        const uint8_t* p = wire;
#else
        const uint8_t* p = s.page(pages[at + i]);
#endif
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

bool StateJournal::stage(uint32_t count, const std::vector<std::vector<uint8_t>>& blocks, uint32_t expected) {
    if (!pages.empty() || expected > count) return false;
    StateJournal next;
    for (const auto& block : blocks) {
        Reader r(block.data(), block.size());
        const uint32_t flags = r.u32(), n = flags & ~kStatePackedBlock;
        if (!r.ok() || !n || n > kStatePagesPerBlock || n > expected - next.pages.size()) return false;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t p = r.u32();
            const size_t size = (flags & kStatePackedBlock) ? r.u32() : kStatePage;
            if (!r.ok() || !size || size > kStatePage || size > r.left() || p >= count) return false;
            auto [it, fresh] = next.pages.try_emplace(p);
            if (!fresh) return false;
            auto& dst = it->second;
            const auto* src = r.take(size);
            if (size == kStatePage) std::memcpy(dst.data(), src, size);
            else if (!state_unpack(src, size, dst.data(), dst.size())) return false;
#if defined(__WIIU__)
            const auto raw = dst;
            swap_words(dst.data(), raw.data());
#endif
        }
        if (r.left()) return false;
    }
    if (next.pages.size() != expected) return false;
    pages.swap(next.pages);
    return true;
}

void StateJournal::swap(const StateSource& source) {
    for (auto& [p, page] : pages) std::swap_ranges(page.begin(), page.end(), source.page(p));
    if (source.import) source.import();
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
#if defined(__WIIU__)
                if (n == kStatePage) swap_words(s.page(p), bytes);
                else if (state_unpack(bytes, n, page, kStatePage)) swap_words(s.page(p), page);
#else
                if (n == kStatePage) std::memcpy(s.page(p), bytes, kStatePage);
                else if (state_unpack(bytes, n, page, kStatePage)) std::memcpy(s.page(p), page, kStatePage);
#endif
            }
            ++applied;
        }
        return applied;
    }
    for (uint32_t i = 0; i < k && r.left() >= 4 + kStatePage; ++i) {
        const uint32_t p = r.u32();
        const uint8_t* bytes = r.take(kStatePage);
#if defined(__WIIU__)
        if (p < s.pages) swap_words(s.page(p), bytes);
#else
        if (p < s.pages) std::memcpy(s.page(p), bytes, kStatePage);
#endif
        ++applied;
    }
    return applied;
}

}  // namespace rac::net

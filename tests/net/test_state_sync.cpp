// rac/net/state_sync.h: the page hash, the state's hash, the hash list and the pages blocks are rac1's (net_play's
// hash_page / state_hash / guest_send_hashes / serve_member / guest_apply, 2026-12-11) byte for byte; rac1's code is
// copied here as the reference. A transfer between two sources makes them equal; flush and import are called where rac1
// calls them; pages past the count are skipped but counted; a short block stops at its end.
#include <rac/net/state_sync.h>

#include <cstring>
#include <random>

#include "check.h"

using namespace rac::net;

namespace {

uint64_t ref_hash_page(const uint8_t* p) {
    uint64_t a = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < 4096; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        a = (a ^ w) * 0x100000001b3ull;
        a ^= a >> 29;
    }
    return a;
}

struct Mem {
    std::vector<uint8_t> bytes;
    int flushes = 0, imports = 0;
    StateSource source() {
        StateSource s;
        s.pages = static_cast<uint32_t>(bytes.size() / kStatePage);
        s.page = [this](uint32_t p) { return bytes.data() + static_cast<size_t>(p) * kStatePage; };
        s.flush = [this] { ++flushes; };
        s.import = [this] { ++imports; };
        return s;
    }
};

}  // namespace

int main() {
    std::mt19937_64 rng(11);
    constexpr uint32_t kPages = 37;
    Mem host, guest;
    host.bytes.resize(kPages * kStatePage);
    for (auto& b : host.bytes) b = static_cast<uint8_t>(rng());
    guest.bytes = host.bytes;
    for (int i = 0; i < 9; ++i) guest.bytes[(rng() % kPages) * kStatePage + rng() % kStatePage] ^= 0x5a;
    const StateSource hs = host.source(), gs = guest.source();

    for (uint32_t p = 0; p < kPages; ++p) CHECK(state_page_hash(hs.page(p)) == ref_hash_page(hs.page(p)));
    uint64_t want = 1469598103934665603ull;
    for (uint32_t p = 0; p < kPages; ++p) want = (want ^ ref_hash_page(hs.page(p))) * 1099511628211ull;
    CHECK(state_hash(hs) == want);
    CHECK(host.flushes == 1);

    // the guest's request: u32 n, the hashes (rac1 puts its level word before it)
    std::vector<uint8_t> req;
    state_page_hashes(gs, req);
    CHECK(guest.flushes == 1);
    CHECK(req.size() == 4 + kPages * 8);
    uint32_t n = 0;
    std::memcpy(&n, req.data(), 4);
    CHECK(n == kPages);
    for (uint32_t p = 0; p < kPages; ++p) {
        uint64_t h;
        std::memcpy(&h, req.data() + 4 + p * 8, 8);
        CHECK(h == ref_hash_page(gs.page(p)));
    }
    const std::vector<uint32_t> differ = state_pages_differing(hs, req.data() + 4, n);
    CHECK(!differ.empty() && differ.size() <= 9);
    for (uint32_t p : differ) CHECK(std::memcmp(hs.page(p), gs.page(p), kStatePage) != 0);

    // blocks of 2 pages: rac1's layout (u32 k, then u32 page and its bytes)
    uint32_t applied = 0;
    for (size_t at = 0; at < differ.size(); at += 2) {
        const std::vector<uint8_t> b = state_pages_block(hs, differ, at, 2);
        const uint32_t k = static_cast<uint32_t>(std::min<size_t>(2, differ.size() - at));
        CHECK(b.size() == 4 + k * (4 + kStatePage));
        uint32_t kk = 0, p0 = 0;
        std::memcpy(&kk, b.data(), 4);
        std::memcpy(&p0, b.data() + 4, 4);
        CHECK(kk == k && p0 == differ[at]);
        CHECK(std::memcmp(b.data() + 8, hs.page(differ[at]), kStatePage) == 0);
        applied += state_pages_apply(gs, b.data(), b.size());
    }
    CHECK(applied == differ.size());
    CHECK(guest.bytes == host.bytes);
    CHECK(state_hash(gs) == want);

    // a page past the count: skipped, counted; a cut block: stops at its end
    {
        std::vector<uint8_t> b(4 + 2 * (4 + kStatePage), 0xee);
        const uint32_t k = 2, far = kPages + 5, p1 = 3;
        std::memcpy(b.data(), &k, 4);
        std::memcpy(b.data() + 4, &far, 4);
        std::memcpy(b.data() + 8 + kStatePage, &p1, 4);
        const std::vector<uint8_t> before = guest.bytes;
        CHECK(state_pages_apply(gs, b.data(), b.size()) == 2);
        CHECK(guest.bytes[3 * kStatePage] == 0xee);
        guest.bytes = before;
        CHECK(state_pages_apply(gs, b.data(), b.size() - 1) == 1);
        CHECK(state_pages_apply(gs, b.data(), 3) == 0);
    }
    // a request longer than the source: only the source's pages looked at
    {
        std::vector<uint8_t> big(static_cast<size_t>(kPages + 4) * 8, 0);
        CHECK(state_pages_differing(hs, big.data(), kPages + 4).size() == kPages);
        CHECK(state_pages_differing(hs, big.data(), 3).size() == 3);
        // a count larger than what came with it: what came
        const std::vector<uint8_t> cut(2 * 8 + 7, 0);
        CHECK(state_pages_differing(hs, cut.data(), cut.size(), kPages).size() == 2);
        CHECK(state_pages_differing(hs, nullptr, 0, kPages).empty());
    }
    CHECK(state_pages_block(hs, differ, differ.size()).size() == 4);
    return finish("state_sync");
}

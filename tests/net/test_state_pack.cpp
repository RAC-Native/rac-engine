// rac/net/state_pack.h and state_sync.h's packed blocks: the codec gives back every page it packs (zeros, words, repeats,
// noise, a page like the EE's), never reads or writes outside its buffers on a bad input; a packed block applies as a raw
// one, a bad page in it is skipped and the rest apply; and on the simulated network a host and a guest pack only when both
// agreed engine.state_pack: packed and raw peers in both directions end with the same state.
#include <rac/net/session.h>
#include <rac/net/state_pack.h>
#include <rac/net/state_sync.h>

#include <cstring>
#include <random>
#include <algorithm>

#include "check.h"

using namespace rac::net;

namespace {

constexpr uint64_t kStep = 16'667;
constexpr uint32_t kType = kFirstGameMessageType;

bool round_trip(const std::vector<uint8_t>& in, size_t* packed = nullptr) {
    std::vector<uint8_t> p;
    state_pack(in.data(), in.size(), p);
    if (packed) *packed = p.size();
    std::vector<uint8_t> out(in.size() + 1, 0xcd);
    if (!state_unpack(p.data(), p.size(), out.data(), in.size())) return false;
    if (out[in.size()] != 0xcd) return false;  // (nothing written past)
    out.pop_back();
    if (out != in) return false;
    // one byte short or long: refused
    if (!in.empty() && state_unpack(p.data(), p.size(), out.data(), in.size() - 1)) return false;
    std::vector<uint8_t> big(in.size() + 1);
    return !state_unpack(p.data(), p.size(), big.data(), in.size() + 1);
}

// a page as the EE's RAM looks: words, floats, pointers into a region, runs of zeros, a few repeats
std::vector<uint8_t> ee_like(std::mt19937_64& rng) {
    std::vector<uint8_t> v(kStatePage, 0);
    for (size_t i = 0; i < kStatePage; i += 4) {
        uint32_t w = 0;
        switch (rng() % 8) {
            case 0: case 1: case 2: w = 0; break;
            case 3: w = 0x3f800000u; break;
            case 4: w = 0x00200000u + static_cast<uint32_t>(rng() % 0x10000) * 16; break;
            case 5: w = static_cast<uint32_t>(rng() % 256); break;
            default: w = static_cast<uint32_t>(rng());
        }
        std::memcpy(v.data() + i, &w, 4);
    }
    return v;
}

struct Mem {
    std::vector<uint8_t> bytes;
    StateSource source() {
        StateSource s;
        s.pages = static_cast<uint32_t>(bytes.size() / kStatePage);
        s.page = [this](uint32_t p) { return bytes.data() + static_cast<size_t>(p) * kStatePage; };
        return s;
    }
};

void test_codec() {
    std::mt19937_64 rng(5);
    CHECK(round_trip({}));
    CHECK(round_trip({1}));
    CHECK(round_trip({1, 2, 3}));
    CHECK(round_trip({1, 2, 3, 4, 1, 2, 3, 4, 1}));
    size_t n = 0;
    CHECK(round_trip(std::vector<uint8_t>(kStatePage, 0), &n));
    CHECK(n < 40);
    std::vector<uint8_t> noise(kStatePage);
    for (auto& b : noise) b = static_cast<uint8_t>(rng());
    CHECK(round_trip(noise, &n));
    CHECK(n <= kStatePage + kStatePage / 255 + 16);  // (noise: literals, a few bytes more)
    size_t total = 0;
    for (int i = 0; i < 64; ++i) {
        const std::vector<uint8_t> p = ee_like(rng);
        CHECK(round_trip(p, &n));
        total += n;
    }
    CHECK(total < 64 * kStatePage * 3 / 4);
    // long runs (lengths past 15 and 255) and an overlapping match
    std::vector<uint8_t> runs;
    for (int k = 0; k < 40; ++k) runs.insert(runs.end(), static_cast<size_t>(rng() % 700), static_cast<uint8_t>(rng()));
    CHECK(round_trip(runs));
    std::vector<uint8_t> lits(600);
    for (auto& b : lits) b = static_cast<uint8_t>(rng());
    lits.insert(lits.end(), 300, 0);
    CHECK(round_trip(lits));

    // a bad input: false or a page, never past the buffers (the sanitizers' build catches a stray access)
    std::vector<uint8_t> packed;
    state_pack(ee_like(rng).data(), kStatePage, packed);
    std::vector<uint8_t> out(kStatePage);
    CHECK(!state_unpack(packed.data(), 0, out.data(), kStatePage));
    for (size_t cut = 0; cut < packed.size(); cut += 7) (void)state_unpack(packed.data(), cut, out.data(), kStatePage);
    for (int i = 0; i < 4000; ++i) {
        std::vector<uint8_t> bad = packed;
        for (int k = 0; k < 1 + static_cast<int>(rng() % 4); ++k) bad[rng() % bad.size()] = static_cast<uint8_t>(rng());
        (void)state_unpack(bad.data(), bad.size(), out.data(), kStatePage);
        std::vector<uint8_t> junk(1 + rng() % 64);
        for (auto& b : junk) b = static_cast<uint8_t>(rng());
        (void)state_unpack(junk.data(), junk.size(), out.data(), kStatePage);
    }
    const uint8_t far[] = {0x00, 0xff, 0xff};  // (an offset before the start)
    CHECK(!state_unpack(far, sizeof far, out.data(), kStatePage));
}

void test_blocks() {
    std::mt19937_64 rng(9);
    constexpr uint32_t kPages = 29;
    Mem host, guest;
    for (uint32_t p = 0; p < kPages; ++p) {
        std::vector<uint8_t> v = ee_like(rng);
        if (p == 4)
            for (auto& b : v) b = static_cast<uint8_t>(rng());  // (one that does not pack: raw in the block)
        host.bytes.insert(host.bytes.end(), v.begin(), v.end());
    }
    guest.bytes.assign(host.bytes.size(), 0);
    const StateSource hs = host.source(), gs = guest.source();
    std::vector<uint32_t> all;
    for (uint32_t p = 0; p < kPages; ++p) all.push_back(p);
    size_t raw = 0, packed = 0;
    uint32_t applied = 0;
    for (size_t at = 0; at < all.size(); at += 10) {
        const std::vector<uint8_t> b = state_pages_block_packed(hs, all, at, 10);
        const std::vector<uint8_t> r = state_pages_block(hs, all, at, 10);
        raw += r.size();
        packed += b.size();
        uint32_t k = 0;
        std::memcpy(&k, b.data(), 4);
        CHECK((k & kStatePackedBlock) != 0 && (k & ~kStatePackedBlock) == std::min<size_t>(10, all.size() - at));
        applied += state_pages_apply(gs, b.data(), b.size());
    }
    CHECK(applied == kPages);
    CHECK(guest.bytes == host.bytes);
    CHECK(packed < raw * 3 / 4);
    CHECK(state_hash(gs) == state_hash(hs));

    // a bad page in a packed block: skipped, the next still applies; a cut block stops at its end
    std::vector<uint8_t> b = state_pages_block_packed(hs, {1, 2}, 0, 2);
    uint32_t n1 = 0;
    std::memcpy(&n1, b.data() + 8, 4);
    if (n1 > 2 && n1 < kStatePage) b[12 + n1 - 1] ^= 0xff;  // (its last literal byte turned into a wrong one or a bad end)
    b[12] = 0xff;  // (its first token: 15 literals with a length that runs past the page)
    std::fill(guest.bytes.begin(), guest.bytes.end(), 0);
    CHECK(state_pages_apply(gs, b.data(), b.size()) == 2);
    CHECK(std::memcmp(gs.page(2), hs.page(2), kStatePage) == 0);
    CHECK(std::memcmp(gs.page(1), hs.page(1), kStatePage) != 0);
    CHECK(state_pages_apply(gs, b.data(), 12 + n1 - 1) == 0);
    CHECK(state_pages_apply(gs, b.data(), 3) == 0);
    // a page past the count: skipped and counted, as a raw block's
    const std::vector<uint32_t> far = {kPages + 3, 0};
    Mem bigger;
    bigger.bytes.resize(static_cast<size_t>(kPages + 4) * kStatePage, 0x11);
    const std::vector<uint8_t> f = state_pages_block_packed(bigger.source(), far, 0);
    CHECK(state_pages_apply(gs, f.data(), f.size()) == 2);
    CHECK(guest.bytes[0] == 0x11);
}

SessionConfig config(const char* name, uint64_t seed, bool pack) {
    SessionConfig c;
    c.endpoint.hello.game_id = 4;
    c.endpoint.hello.build = "pack-test";
    c.endpoint.seed = seed;
    c.local_names = {name};
    c.state_pack = pack;
    return c;
}

struct World {
    LoopbackNetwork net{3};
    uint64_t now = 1'000'000;
    std::vector<Session*> all;
    std::vector<std::vector<SessionEvent>> got;
    void step(int n) {
        for (int i = 0; i < n; ++i) {
            now += kStep;
            net.set_time(now);
            for (size_t k = 0; k < all.size(); ++k) {
                all[k]->update(now);
                SessionEvent e;
                while (all[k]->poll(e)) got[k].push_back(std::move(e));
            }
        }
    }
};

// what a game does: the pages to `to`, packed when that peer agreed it; the receiver applies whichever came
void peers(bool host_packs, bool guest_packs) {
    World w;
    auto host = Session::host(w.net.create(), config("H", 1, host_packs));
    const Address at = host->endpoint().transport().local_address();
    auto g = Session::join(w.net.create(), config("G", 2, guest_packs), at, w.now);
    w.all = {host.get(), g.get()};
    w.got.resize(2);
    w.step(30);
    CHECK(g->member() != kNoMember);
    const bool both = host_packs && guest_packs;
    CHECK(host->state_pack_with(g->member()) == both);
    CHECK(g->state_pack_with(kHostMember) == both);
    CHECK(!host->state_pack_with(77));

    std::mt19937_64 rng(host_packs * 2 + guest_packs);
    Mem a, b, a2, b2;  // the host's state to the guest, and a guest's (a room's) to the host
    for (int p = 0; p < 40; ++p) {
        const std::vector<uint8_t> x = ee_like(rng), y = ee_like(rng);
        a.bytes.insert(a.bytes.end(), x.begin(), x.end());
        b.bytes.insert(b.bytes.end(), y.begin(), y.end());
    }
    a2.bytes.assign(a.bytes.size(), 0);
    b2.bytes.assign(b.bytes.size(), 0);
    std::vector<uint32_t> pages;
    for (uint32_t p = 0; p < 40; ++p) pages.push_back(p);
    const auto block = [&](Session& s, uint8_t to, Mem& m) {
        return s.state_pack_with(to) ? state_pages_block_packed(m.source(), pages, 0) : state_pages_block(m.source(), pages, 0);
    };
    const std::vector<uint8_t> down = block(*host, g->member(), a), up = block(*g, kHostMember, b);
    uint32_t k1 = 0, k2 = 0;
    std::memcpy(&k1, down.data(), 4);
    std::memcpy(&k2, up.data(), 4);
    CHECK(((k1 & kStatePackedBlock) != 0) == both && ((k2 & kStatePackedBlock) != 0) == both);
    CHECK(host->send_block(g->member(), kType, down.data(), down.size()));
    CHECK(g->send_block(kHostMember, kType, up.data(), up.size()));
    w.step(240);
    bool got_down = false, got_up = false;
    for (const auto& e : w.got[1])
        if (e.kind == SessionEvent::Kind::kMessage && e.type == kType)
            got_down = state_pages_apply(a2.source(), e.data.data(), e.data.size()) == 40;
    for (const auto& e : w.got[0])
        if (e.kind == SessionEvent::Kind::kMessage && e.type == kType)
            got_up = state_pages_apply(b2.source(), e.data.data(), e.data.size()) == 40;
    CHECK(got_down && got_up);
    CHECK(a2.bytes == a.bytes && b2.bytes == b.bytes);
}

}  // namespace

int main() {
    test_codec();
    test_blocks();
    peers(true, true);
    peers(true, false);
    peers(false, true);
    peers(false, false);
    return finish("state_pack");
}

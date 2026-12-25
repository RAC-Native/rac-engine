// docs/gs.md, G2: the engine's GS replica (rac::gs) against rac2's (rac2::gs, runtime/gs at the commit it was taken from), fed the
// same GIF data, compared byte for byte. Game-free: the streams are made here, at random from a seed, and cover the GIF's three
// formats (PACKED with every register form, REGLIST, IMAGE) on the three paths, uploads in every format the replica writes, the
// local -> host transfer, CLUTs (CT32 / CT16, CSM1), textures in every format with TEXA, mipmaps (MIPTBP1, LCM 0 / 1, MMIN), the
// primitive types, IIP, FST, CTXT, PRMODECONT, XYOFFSET, scissor, the alpha / destination alpha / depth tests, blending, fog,
// frames CT32 / CT24 / CT16 / CT16S and depth Z32 / Z24 / Z16 / Z16S.
//
// Each primitive is compared at its kick (type, the drawing state, the vertices bit for bit, the texture's and the mip levels'
// texels, the marks), then drawn by both rasters (gs_raster: render to texture seen by later kicks), the local memory compared
// after every transfer. Then the same with the runs of triangles batched (set_batch_runs), compared and not drawn.
//
// Built by tests/gs/run.sh against a git archive of rac2-native-game (never its checkout): rac2's files are not in this repository.
#include <rac/gs/gs_raster.h>
#include <rac/gs/gs_replica.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/gs/gs_raster.h>
#include <runtime/kernel/ee_memory.h>

#include "fake_vu1.h"
#include "g2_streams.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

FakeVu1& g2_rac2_vu();  // (rac2_stubs.cpp: rac2's VU1)

namespace {

namespace A = rac::gs;   // the engine's
namespace B = rac2::gs;  // rac2's

struct Fail {
    std::string what;
};
long g_fails = 0;
long g_prims = 0, g_tex = 0, g_mips = 0, g_checks = 0;
long g_packed = 0;
long g_again = 0;  // (images under another id than rac2's: made again past the budget, or after one that was)
long g_chains = 0, g_tags = 0, g_skipped = 0;  // (PATH1 transfers fed while the replicas take their triangle tags at once)
std::string g_where;

void fail(const std::string& what) {
    if (++g_fails <= 20) std::fprintf(stderr, "g2: %s: %s\n", g_where.c_str(), what.c_str());
}

template <class T>
bool same_bits(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) == 0; }

bool same_state(const A::DrawState& a, const B::DrawState& b) {
    static_assert(sizeof(A::DrawState) == sizeof(B::DrawState));
    return std::memcmp(&a, &b, sizeof a) == 0;
}
bool same_vertex(const A::Vertex& a, const B::Vertex& b) {
    return same_bits(a.x, b.x) && same_bits(a.y, b.y) && a.z == b.z && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a &&
           same_bits(a.q, b.q) && same_bits(a.s, b.s) && same_bits(a.t, b.t) && same_bits(a.u, b.u) && same_bits(a.v, b.v) && a.fog == b.fog;
}
bool same_tex(const std::shared_ptr<const A::TexImage>& a, const std::shared_ptr<const B::TexImage>& b) {
    if ((a == nullptr) != (b == nullptr)) return false;
    if (a == nullptr) return true;
    ++g_tex;
    return a->w == b->w && a->h == b->h && a->px == b->px;
}
// The ids: the engine's replica gives a texture's decode back past a budget (Gs::snap_take) and makes it again under a new id, and holds a
// texture loaded at several addresses once; rac2's keeps each one. So not the same numbers, but the texels of an engine id are its for
// good (the GPU's caches go by it), and `prev` an older id: of one of the images rac2's `prev` or this one stand for -- or none, the image
// replaced being another TEX0's too
struct Ids {
    std::unordered_map<uint64_t, std::unordered_set<uint64_t>> of;  // the engine's id -> rac2's
    std::unordered_map<uint64_t, std::vector<uint32_t>> px;         // its texels
    bool same(const A::TexImage& a, const B::TexImage& b) {
        if (a.id == 0 || a.prev >= a.id) return false;
        if (px.try_emplace(a.id, a.px).first->second != a.px) return false;
        if (of[a.id].insert(b.id).second && a.id != b.id) ++g_again;
        if (a.prev == 0 || (a.prev == b.prev && a.id == b.id)) return true;
        const auto p = of.find(a.prev);
        return p == of.end() || p->second.count(b.prev) != 0 || p->second.count(b.id) != 0 || of[a.id].size() > 1;  // (not found: a decode no primitive was compared with)
    }
};

void compare(const A::Primitive& a, const B::Primitive& b, Ids& ids) {
    ++g_prims;
    if (a.type != b.type) return fail("type " + std::to_string(a.type) + " / " + std::to_string(b.type));
    if (!same_state(a.st, b.st)) return fail("drawing state");
    if (a.v.size() != b.v.size()) return fail("vertex count");
    for (size_t i = 0; i < a.v.size(); ++i)
        if (!same_vertex(a.v[i], b.v[i])) return fail("vertex " + std::to_string(i));
    if (a.tex_frame != b.tex_frame || a.mip_lo != b.mip_lo || a.mip_n != b.mip_n || std::memcmp(a.mip_tex0, b.mip_tex0, sizeof a.mip_tex0) != 0)
        return fail("texture / mip levels");
    if (!same_tex(a.tex, b.tex)) return fail("texels");
    if (a.tex != nullptr && !ids.same(*a.tex, *b.tex)) return fail("texture's id");
    for (int l = 0; l < 3; ++l) {
        if (a.mip_tex[l] != nullptr) ++g_mips;
        if (!same_tex(a.mip_tex[l], b.mip_tex[l])) return fail("mip level " + std::to_string(l + 1) + " texels");
        if (a.mip_tex[l] != nullptr && !ids.same(*a.mip_tex[l], *b.mip_tex[l])) return fail("mip level " + std::to_string(l + 1) + " id");
    }
    if (a.vu != b.vu || a.vu_start != b.vu_start || a.clip != b.clip) return fail("marks");
    // (rac2's marks with no game state set: all clear, as the engine's `marks`)
    if (a.marks != 0 || b.moby || b.sub != 0 || b.wide || b.fx != 0 || b.fx_id != 0) return fail("game marks");
}

struct Pair {
    A::Gs a;
    B::Gs b;
    std::vector<A::Primitive> pa;
    std::vector<B::Primitive> pb;
    Ids ids;
    bool draw = true;
    Pair(bool batch, bool draw_) : draw(draw_) {
        a.set_primitive_sink([this](A::Primitive& p) {
            if (draw) A::raster(a, p);
            pa.push_back(p);
        });
        b.set_primitive_sink([this](B::Primitive& p) {
            if (draw) B::raster(b, p);
            pb.push_back(p);
        });
        a.set_batch_runs(batch);
        b.set_batch_runs(batch);
    }
    // the same data to both, then the kicks compared in order (with a sink the primitives come during the call: a draws all of
    // its own first, then b; each raster sees its own memory only, so the order between them does not matter)
    void feed(const uint8_t* p, uint32_t qwc, int path) {
        const bool vu = path == 0;
        const uint32_t start = path == 1 ? B::Gs::kGifPath2 : path == 0 ? 0x1230 : 0;
        if (a.packed_ok() != b.packed_ok()) fail("packed_ok");
        if (vu && a.packed_ok()) ++g_packed;
        a.gif_kicked(p, qwc, vu, path == 1 ? A::Gs::kGifPath2 : start);
        b.gif_kicked(p, qwc, vu, start);
        compare_now();
    }
    void compare_now() {
        ++g_checks;
        if (pa.size() != pb.size()) fail("primitive count " + std::to_string(pa.size()) + " / " + std::to_string(pb.size()));
        for (size_t i = 0; i < pa.size() && i < pb.size(); ++i) compare(pa[i], pb[i], ids);
        pa.clear();
        pb.clear();
        if (std::memcmp(a.vram(), b.vram(), A::kVram) != 0) {
            size_t at = 0;
            while (a.vram()[at] == b.vram()[at]) ++at;
            fail("local memory, from byte " + std::to_string(at));
        }
        for (uint32_t r = 0; r < A::Gs::kRegs; ++r)
            if (a.reg(r) != b.reg(r)) {
                fail("register " + std::to_string(r));
                break;
            }
        if (a.finish_count() != b.finish_count() || a.generation() != b.generation()) fail("FINISH / generation");
        // a local -> host transfer: both read whole
        while (a.image_read_pending() || b.image_read_pending()) {
            uint8_t da[16 * 64], db[16 * 64];
            const uint32_t na = a.image_read_pending() ? a.read_image(da, 64) : 0, nb = b.image_read_pending() ? b.read_image(db, 64) : 0;
            if (na != nb || std::memcmp(da, db, 16 * na) != 0) {
                fail("local -> host transfer");
                break;
            }
            if (na == 0) break;
        }
    }
};


// ---- the VIF1 chain ----
// EE memory for both: rac2 reads it through ee_ram_ptr_read (its stubs' g_ram), the engine's through Hooks::ee. The skips: rac2's
// set_chain_skips (ranges without program starts: rac2 kicks those without the program's start, the engine's hook would give it),
// the engine's Hooks::chain_skip.
constexpr uint32_t kEe = 4u << 20;
std::vector<uint8_t> g_ee(kEe + (2u << 20), 0);  // (slack: a tag's data is read past its start without a bound, as rac2 does)

struct ChainHooks : A::Hooks {
    std::vector<std::pair<uint32_t, uint32_t>> skips;
    uint32_t tags = 0, ended = 0;
    const uint8_t* ee(uint32_t addr, uint32_t) override { return addr - 1u < kEe - 1 ? g_ee.data() + addr : nullptr; }
    bool chain_skip(uint32_t addr) override {
        for (auto& [a, b] : skips)
            if (addr >= a && addr <= b) return true;
        return false;
    }
    void chain_tag(A::Gs&, uint32_t, bool) override { ++tags; }
    void chain_end(A::Gs&) override {
        skips.clear();
        ++ended;
    }
};
struct EngineVu : A::Vif1 {
    FakeVu1 v;
    uint32_t data_bytes(uint32_t code) override { return v.data_bytes(code); }
    void command(uint32_t code, const uint8_t* data, const Kick& kick) override { v.command(code, data, kick); }
};

// a VIF stream of `n` pieces: DIRECT with a scene's GIF data, UNPACK of a scene's GIF data then MSCAL, NOP / MARK / FLUSH, STMASK,
// STROW, MPG
std::vector<uint8_t> vif_piece(Gen& g, uint32_t k) {
    std::vector<uint8_t> v;
    auto code = [&](uint32_t c) { for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(c >> (8 * i))); };
    auto align16 = [&] { while (v.size() % 16 != 12) code(0); };  // (a DIRECT's code at a quadword's last word: its data aligned)
    const uint32_t what = g.u(8);
    Stream s;
    if (what <= 1 || what == 6) scene(g, s, k);
    if (what == 0 && s.qwc() != 0 && s.qwc() < 4000) {
        align16();
        code(0x50000000u | static_cast<uint32_t>(s.qwc()));
        v.insert(v.end(), s.q.begin(), s.q.end());
    } else if (what == 1 && s.qwc() != 0 && s.qwc() <= 256) {
        const uint32_t at = g.u(1024 - static_cast<uint32_t>(s.qwc()) + 1);
        code(0x6c000000u | (static_cast<uint32_t>(s.qwc()) & 0xff) << 16 | at);
        v.insert(v.end(), s.q.begin(), s.q.end());
        code((g.p(80) ? 0x14000000u : 0x17000000u) | at);
    } else if (what == 6 && s.qwc() != 0 && s.qwc() <= 256) {
        // an UNPACK at a quadword's last word, no MSCAL: its data ends on a quadword (the tag's data may end there too); a later
        // piece's MSCAL or MSCNT kicks it
        align16();
        code(0x6c000000u | (static_cast<uint32_t>(s.qwc()) & 0xff) << 16 | g.u(4) * 256);
        v.insert(v.end(), s.q.begin(), s.q.end());
    } else if (what == 7) {
        code(g.p(50) ? 0x14000000u | g.u(4) * 256 : 0x17000000u);
    } else if (what == 2) {
        code(g.p(50) ? 0x07000000u | g.u(0x10000) : 0x11000000u);
    } else if (what == 3) {
        code(0x20000000u);
        code(static_cast<uint32_t>(g.rng()));
    } else if (what == 4) {
        code(0x30000000u);
        for (int i = 0; i < 4; ++i) code(static_cast<uint32_t>(g.rng()));
    } else {
        const uint32_t n = 1 + g.u(4);
        code(0x4a000000u | n << 16);
        for (uint32_t i = 0; i < 2 * n; ++i) code(static_cast<uint32_t>(g.rng()));
    }
    return v;
}

// A chain in EE memory: tags CNT / NEXT / REF / REFS / CALL (to a sub chain ending RET) / RET, ended by END or REFE or by `end`.
// Each tag's codes at 8 and 12: NOPs, or at 12 a DIRECT whose data is the tag's (the first quadwords). The rest of its data a stream.
struct Chain {
    uint32_t first = 0, end = 0;
    std::vector<std::pair<uint32_t, uint32_t>> skips;
};
Chain make_chain(Gen& g, uint32_t k) {
    std::fill(g_ee.begin(), g_ee.begin() + kEe, 0);
    uint32_t heap = 0x10000;  // (the tags' and data's room, upwards)
    auto room = [&](uint32_t bytes) {
        const uint32_t a = heap;
        heap += (bytes + 15) & ~15u;
        return a;
    };
    auto put_tag = [&](uint32_t at, uint32_t qwc, uint32_t id, uint32_t a, uint32_t c8, uint32_t c12) {
        const uint64_t lo = qwc | static_cast<uint64_t>(id) << 28 | static_cast<uint64_t>(a) << 32;
        std::memcpy(&g_ee[at], &lo, 8);
        std::memcpy(&g_ee[at + 8], &c8, 4);
        std::memcpy(&g_ee[at + 12], &c12, 4);
    };
    // a tag's data: a stream padded to quadwords; c12 a DIRECT over the first part when the stream starts with GIF data
    auto data_of = [&](uint32_t& c12) {
        std::vector<uint8_t> d;
        c12 = 0;
        if (g.p(30)) {
            Stream s;
            scene(g, s, k);
            if (s.qwc() != 0 && s.qwc() < 4000) {
                c12 = 0x50000000u | static_cast<uint32_t>(s.qwc());
                d = s.q;
            }
        }
        const int n = static_cast<int>(g.u(4));
        for (int i = 0; i < n; ++i) {
            auto p = vif_piece(g, k);
            d.insert(d.end(), p.begin(), p.end());
        }
        while (d.size() % 16 != 0) d.push_back(0);
        return d;
    };
    Chain c;
    const int tags = 2 + static_cast<int>(g.u(12));
    uint32_t at = room(16);
    c.first = at;
    for (int t = 0; t < tags; ++t) {
        uint32_t c12;
        std::vector<uint8_t> d = data_of(c12);
        const uint32_t qwc = static_cast<uint32_t>(d.size() / 16);
        const uint32_t c8 = g.p(20) ? 0x07000000u | g.u(0x10000) : 0;
        const bool last = t == tags - 1;
        const uint32_t kind = last ? (g.p(20) ? 99 : g.p(50) ? 7 : 0) : g.u(5);
        if (g.p(10)) c.skips.push_back({at, at});
        if (kind == 7 || kind == 99) {  // END: the data follows the tag (or the walk ends at `end`, no END)
            const uint32_t data = room(qwc * 16);
            std::memcpy(&g_ee[data], d.data(), d.size());
            put_tag(at, qwc, kind == 99 ? 1 : 7, 0, c8, c12);
            if (kind == 99) c.end = room(16);  // (a CNT, then `end`: the next tag's address)
            break;
        }
        if (kind == 0 || (last && kind == 0)) {  // REFE (last) or REF / REFS: the data elsewhere, the next tag after this one
            const uint32_t data = room(qwc * 16 + 4096) + 4096;
            std::memcpy(&g_ee[data], d.data(), d.size());
            put_tag(at, qwc, last ? 0 : (g.p(50) ? 3 : 4), data, c8, c12);
            if (last) break;
            at = room(16);
            continue;
        }
        if (kind == 1) {  // CNT: the data after the tag, the next tag after the data
            room(qwc * 16);
            std::memcpy(&g_ee[at + 16], d.data(), d.size());
            put_tag(at, qwc, 1, 0, c8, c12);
            at = room(16);
            continue;
        }
        if (kind == 2) {  // NEXT: the data after the tag, the next tag elsewhere
            room(qwc * 16);
            std::memcpy(&g_ee[at + 16], d.data(), d.size());
            const uint32_t next = room(16 + 256) + 256;
            put_tag(at, qwc, 2, next, c8, c12);
            at = next;
            continue;
        }
        // CALL: the data after the tag; a sub chain of a CNT then RET; back after the CALL's data
        room(qwc * 16);
        std::memcpy(&g_ee[at + 16], d.data(), d.size());
        const uint32_t sub = room(16);
        uint32_t s12;
        std::vector<uint8_t> sd = data_of(s12);
        room(sd.size());
        std::memcpy(&g_ee[sub + 16], sd.data(), sd.size());
        const uint32_t ret = room(16);
        put_tag(sub, static_cast<uint32_t>(sd.size() / 16), 1, 0, 0, s12);
        put_tag(ret, 0, 6, 0, 0, 0);
        put_tag(at, qwc, 5, sub, c8, c12);
        at = room(16);
        if (heap > kEe - (1u << 20)) break;
    }
    if (c.end == 0 && heap < kEe) {
        // (unterminated walks stop at a zero tag: REFE of nothing)
    }
    return c;
}

void run_chains(uint64_t seed, int chains) {
    Gen g(seed);
    rac2::ee_detail::g_ram = g_ee.data();
    rac2::ee_detail::g_read_last = kEe - 1;
    Pair pr(true, false);
    ChainHooks hk;
    EngineVu ev;
    pr.a.set_hooks(&hk);
    pr.a.set_vif1(&ev);
    g2_rac2_vu() = FakeVu1{};
    for (int k = 0; k < chains; ++k) {
        g_where = "chain seed " + std::to_string(seed) + " chain " + std::to_string(k);
        Chain c = make_chain(g, static_cast<uint32_t>(k));
        hk.skips = c.skips;
        std::vector<B::Gs::SkipRange> rs;
        for (auto& [a, b] : c.skips) rs.push_back({a, b, {}, 0, false});
        pr.b.set_chain_skips(rs);
        const uint64_t sk_a = pr.a.skipped_tags(), sk_b = pr.b.skipped_tags();
        if (g.p(50)) {
            A::Gs::ChainCapture cap;
            pr.a.capture_chain(c.first, c.end, cap);
            hk.skips = c.skips;  // (the walk on the capture asks again)
            pr.a.vif1_chain(cap);
        } else {
            pr.a.vif1_chain(c.first, c.end);
        }
        pr.b.vif1_chain(c.first, c.end);
        ++g_chains;
        g_tags += hk.tags;
        hk.tags = 0;
        if (pr.a.skipped_tags() - sk_a != pr.b.skipped_tags() - sk_b) fail("skipped tags");
        g_skipped += pr.a.skipped_tags() - sk_a;
        if (std::memcmp(ev.v.mem, g2_rac2_vu().mem, sizeof ev.v.mem) != 0) fail("VU1 memory");
        pr.compare_now();
        if (pr.a.gif_chain_end() != pr.b.gif_chain_end()) fail("gif_chain_end");
    }
}

void run(uint64_t seed, int scenes, bool batch) {
    Gen g(seed);
    Pair pr(batch, !batch);
    for (int k = 0; k < scenes; ++k) {
        g_where = std::string(batch ? "batched" : "drawn") + " seed " + std::to_string(seed) + " scene " + std::to_string(k);
        Stream s;
        scene(g, s, static_cast<uint32_t>(k));
        // handed over in pieces (a tag and its data may arrive in separate transfers), each on a path: PATH3 mostly, PATH2, a VU1 kick
        size_t at = 0;
        const size_t n = s.qwc();
        // (batched: the scene on PATH1 or PATH3, a VU program's kick or the GIF channel's -- PATH1 with whole triangle tags in one
        // transfer is packed_tris')
        const int path = batch && g.p(60) ? 0 : 2;
        while (at < n) {
            const size_t len = g.p(60) ? n - at : std::max<size_t>(1, g.u(static_cast<uint32_t>(n - at)) + 1);
            // (PATH3: a piece of a tag on another path would start that path's own tag; run_paths interleaves the paths)
            pr.feed(s.q.data() + 16 * at, static_cast<uint32_t>(len), path);
            at += len;
        }
        if (g.p(5)) {
            if (pr.a.gif_chain_end() != pr.b.gif_chain_end()) fail("gif_chain_end");
        }
    }
    // the display: both read their memory the same
    B::Pcrtc cb;
    A::Pcrtc ca;
    cb.pmode = ca.pmode = 1;
    cb.smode2 = ca.smode2 = 1;
    cb.dispfb1 = ca.dispfb1 = 4ull << 9;
    cb.display1 = ca.display1 = (2559ull << 32) | (447ull << 44);
    std::vector<uint32_t> ra, rb;
    int wa = 0, ha = 0, wb = 0, hb = 0;
    const bool oa = A::read_display(pr.a, ca, ra, wa, ha), ob = B::read_display(pr.b, cb, rb, wb, hb);
    if (oa != ob || wa != wb || ha != hb || ra != rb) fail("read_display");
}

// whole tags on each path, interleaved: each path's tag in progress kept apart
void run_paths(uint64_t seed, int scenes) {
    Gen g(seed);
    Pair pr(false, true);
    for (int k = 0; k < scenes; ++k) {
        g_where = "paths seed " + std::to_string(seed) + " scene " + std::to_string(k);
        Stream s[3];
        for (auto& st : s) scene(g, st, static_cast<uint32_t>(k));
        size_t at[3] = {0, 0, 0};
        for (;;) {
            int path = static_cast<int>(g.u(3));
            if (at[path] >= s[path].qwc()) {
                path = at[0] < s[0].qwc() ? 0 : at[1] < s[1].qwc() ? 1 : at[2] < s[2].qwc() ? 2 : -1;
                if (path < 0) break;
            }
            const size_t left = s[path].qwc() - at[path];
            const size_t len = std::max<size_t>(1, g.u(static_cast<uint32_t>(std::min<size_t>(left, 24))) + 1);
            pr.feed(s[path].q.data() + 16 * at[path], static_cast<uint32_t>(len), path);
            at[path] += len;
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    const int scenes = argc > 1 ? std::atoi(argv[1]) : 300;
    const int seeds = argc > 2 ? std::atoi(argv[2]) : 4;
    for (int sd = 1; sd <= seeds; ++sd) {
        run(static_cast<uint64_t>(sd), scenes, false);
        run(static_cast<uint64_t>(sd) * 7919, scenes, true);
        run_paths(static_cast<uint64_t>(sd) * 104729, scenes / 3);
        run_chains(static_cast<uint64_t>(sd) * 1299709, scenes / 2);
    }
    std::printf("g2: %ld VIF1 chains (%ld tags, %ld skipped) walked\n", g_chains, g_tags, g_skipped);
    std::printf("g2: %ld transfers (%ld on PATH1 with packed_tris), %ld primitives (%ld textures, %ld mip levels, %ld images under another id) compared: %s\n", g_checks,
                g_packed, g_prims, g_tex, g_mips, g_again,
                g_fails == 0 ? "the same" : (std::to_string(g_fails) + " differences").c_str());
    return g_fails == 0 ? 0 : 1;
}

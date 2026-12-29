#pragma once
// rac/collision/collide.h: the collision queries of the four games, one copy (docs/shared-collision.md). RAC1's hand-written ones
// (rac1's src/game/collision/collide_*.cpp: the original's VU0 macro code as plain C++, its work on the host's stack and not in the
// scratchpad), on a game's layout G (layout.h), with the rules RAC2, RAC3 and Deadlocked changed.
//
//   segment_collide   the nearest hit of a segment with the level and the mobys
//   sphere_collide    the nearest contact of a sphere with them, or every triangle and primitive it touches (flag 0x40, from RAC2)
//   capsule_collide   the same for an upright capsule
//   mobys_in_sphere   the mobys a sphere touches
//   sphere_mesh_collide  a sphere with the hero's own collision mesh
//
// They read the level's tree, the mobys' grid and records and the collision data from EE memory, and write what the originals leave
// there for others to read: the hit block, the lists, the contact ring, the joint cache, the mobys' stamps.
#include <rac/collision/layout.h>
#include <rac/math/vu.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace RAC_PS2_NS::collision {

namespace vu = RAC_PS2_NS::math::vu;

namespace detail {
using namespace vu;

inline uint32_t rb(uint32_t a) { return ee_read<uint8_t>(a); }
inline int32_t rsb(uint32_t a) { return ee_read<int8_t>(a); }
inline uint32_t rh(uint32_t a) { return ee_read<uint16_t>(a); }
inline int32_t rsh(uint32_t a) { return ee_read<int16_t>(a); }
inline uint32_t rw(uint32_t a) { return ee_read<uint32_t>(a); }
inline float rf(uint32_t a) { return ee_read<float>(a); }
inline void ww(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }
inline void wb(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
inline void wq(uint32_t a, const L3& v, float w) {
    ee_write<float>(a, v.x);
    ee_write<float>(a + 4, v.y);
    ee_write<float>(a + 8, v.z);
    ee_write<float>(a + 12, w);
}
inline L3 rl3(uint32_t a) { return L3{rf(a), rf(a + 4), rf(a + 8)}; }
inline L3 rs3(uint32_t a) { return L3{static_cast<float>(rsh(a)), static_cast<float>(rsh(a + 2)), static_cast<float>(rsh(a + 4))}; }
inline int16_t s16(int32_t v) { return static_cast<int16_t>(static_cast<uint16_t>(v)); }
inline void put(float (&to)[4], const L3& v, float w = 0.0f) {
    to[0] = v.x;
    to[1] = v.y;
    to[2] = v.z;
    to[3] = w;
}

inline constexpr uint32_t kSpr = 0x70000000u;
inline constexpr float kShrink = std::bit_cast<float>(0x3f7fdf3bu);  // (0.9995: a kept contact must be nearer by this)
inline constexpr float kFrom1024 = 1.0f / 1024.0f, kFrom64 = 1.0f / 64.0f;

// VU0's vf25 .. vf29: the nearest contact's point, normal and triangle, kept in the registers across calls (a contact that sets
// only some of them stores the others as the previous one left them)
struct Contact {
    L3 point{}, normal{}, a{}, b{}, c{};
};

// The vertices a query tests triangles against, with their outcodes (bit 0 below the query's box, bit 1 above, per axis at bits
// 0 / 8 / 16): the original's quadwords at 0x70002000, reached by a triangle's u8 index.
struct Verts {
    struct Vert {
        L3 p;
        uint32_t oc;
    };
    Vert v[256];
    void put(uint32_t i, const L3& p, uint32_t oc) {
        if (i < 256) v[i] = Vert{p, oc};
    }
    const Vert& operator[](uint32_t i) const { return v[i & 0xff]; }
};

// The two buffers the original fetches the level's chunks into by DMA (0x70000000, 0x70001000): chunk k of a query in buffer k & 1.
// A chunk: (u8 triangles, u8 -, u8 vertices, u8 quads; the packed vertices; the triangles' words; the quads' fourth vertices).
struct ChunkBufs {
    static constexpr uint32_t kWords = 0x1000 / 4;
    uint32_t w[2][kWords];
    uint32_t used[2];  // the words of each this query wrote
    void clear_head(uint32_t b) {
        w[b][0] = w[b][1] = 0;
        used[b] = std::max(used[b], 2u);
    }
    void fetch(uint32_t b, uint32_t from, uint32_t quads) {
        const uint32_t src = from & ~15u, n = (quads & 0xffu) * 4;
        for (uint32_t i = 0; i < n; ++i) w[b][i] = rw(src + i * 4);
        used[b] = std::max(used[b], n);
    }
    // the scratchpad's word at `a` as the original finds it in the middle of this query (a primitive that names a joint of a moby
    // with none: its joint pointer is still the scratchpad)
    uint32_t spr_word(uint32_t a) const {
        const uint32_t off = a - kSpr;
        if (off < 0x2000u && (off & 0xfffu) >> 2 < used[off >> 12]) return w[off >> 12][(off & 0xfffu) >> 2];
        return rw(a);
    }
    uint32_t word(uint32_t b, uint32_t off) const { return w[b][(off >> 2) & (kWords - 1)]; }
    uint32_t byte(uint32_t b, uint32_t off) const { return (word(b, off) >> ((off & 3) * 8)) & 0xffu; }
    void set_byte(uint32_t b, uint32_t off, uint32_t v) {
        uint32_t& x = w[b][(off >> 2) & (kWords - 1)];
        const uint32_t sh = (off & 3) * 8;
        x = (x & ~(0xffu << sh)) | ((v & 0xffu) << sh);
    }
};

// A cell's word in the level's collision tree (three levels of (u16 first, u16 count, entries), z then y then x): its chunk's
// offset << 8 | quadwords; 0 outside or empty. (RAC1 0x1efbd0, RAC2 0x2d3be0, RAC3 0x3f83a8, Deadlocked 0x53dbd0: the same)
inline uint32_t tree_cell(uint32_t tree, int32_t x, int32_t y, int32_t z) {
    int32_t i = z - static_cast<int32_t>(rh(tree));
    if (i < 0 || static_cast<int32_t>(rh(tree + 2)) - i <= 0) return 0;
    const uint32_t zl = rh(tree + 4 + static_cast<uint32_t>(i) * 2) << 2;
    if (zl == 0) return 0;
    const uint32_t yn = zl + tree;
    i = y - static_cast<int32_t>(rh(yn));
    if (i < 0 || static_cast<int32_t>(rh(yn + 2)) - i <= 0) return 0;
    const uint32_t yl = rw(yn + 4 + static_cast<uint32_t>(i) * 4);
    if (yl == 0) return 0;
    const uint32_t xn = yl + tree;
    i = x - static_cast<int32_t>(rh(xn));
    if (i < 0 || static_cast<int32_t>(rh(xn + 2)) - i <= 0) return 0;
    return rw(xn + 4 + static_cast<uint32_t>(i) * 4);
}
inline void fetch_cell(ChunkBufs& bufs, uint32_t b, uint32_t tree, uint32_t cell) {
    bufs.clear_head(b);
    if (cell != 0) bufs.fetch(b, (cell >> 8) + tree, cell & 0xff);
}

// A query may read an immutable copy of the level tree. The cell word
// still names the original bytes, including in the contact record.
struct EeTree {
    uint32_t tree;
    uint32_t cell(int32_t x, int32_t y, int32_t z) const { return tree_cell(tree, x, y, z); }
};
template <class G>
auto query_tree(uint32_t tree, bool used) {
    if constexpr (requires { G::tree(tree, used); }) return G::tree(tree, used);
    else return EeTree{tree};
}
template <class Cell>
void fetch_cell(ChunkBufs& bufs, uint32_t b, uint32_t tree, const Cell& cell) {
    if (!cell.words) return fetch_cell(bufs, b, tree, cell.word);
    bufs.clear_head(b);
    const uint32_t n = (cell.word & 0xffu) * 4;
    std::copy_n(cell.words, n, bufs.w[b]);
    bufs.used[b] = std::max(bufs.used[b], n);
}
inline bool present(uint32_t cell) { return cell != 0; }
template <class Cell> bool present(const Cell& cell) { return cell.word != 0; }

// a chunk's packed vertices (x, y 10 bits, z 12 bits, from the cell's centre) unpacked in pairs, with their outcodes; their count
inline uint32_t chunk_vertices(const ChunkBufs& bufs, uint32_t b, const int16_t lo[3], const int16_t hi[3], Verts& verts) {
    const uint32_t nv = bufs.byte(b, 2);
    uint32_t src = 4, vi = 0;
    for (int32_t left = static_cast<int32_t>(nv); left > 0; left -= 2) {
        for (uint32_t h = 0; h < 2; ++h, src += 4, ++vi) {
            const uint32_t pv = bufs.word(b, src);
            const int16_t c[3] = {s16(static_cast<int32_t>((pv & 0x3ff) << 6)), s16(static_cast<int32_t>(((pv >> 10) & 0x3ff) << 6)),
                                  s16(static_cast<int32_t>((pv >> 20) << 4))};
            uint32_t oc = 0;
            for (uint32_t a = 0; a < 3; ++a) {
                if ((static_cast<uint16_t>(c[a] - lo[a]) & 0x8000u) != 0) oc |= 1u << (a * 8);
                if ((static_cast<uint16_t>(hi[a] - c[a]) & 0x8000u) != 0) oc |= 2u << (a * 8);
            }
            verts.put(vi, L3{static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])}, oc);
        }
    }
    return nv;
}
// a chunk's quads: its first triangles again as (a, c, the extra vertex), written in place
inline void chunk_quads(ChunkBufs& bufs, uint32_t b, uint32_t t0, uint32_t tend, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t t = t0 + i * 4;
        const uint32_t c = bufs.byte(b, t + 2), x = bufs.byte(b, tend + i);
        bufs.set_byte(b, t + 1, c);
        bufs.set_byte(b, t + 2, x);
    }
}
// a triangle's word (the bytes a, b, c, flags) in EE memory
inline uint32_t tri_word_ee(uint32_t t) { return rb(t) | rb(t + 1) << 8 | rb(t + 2) << 16 | rb(t + 3) << 24; }

// The level's cells whose box reaches the sphere (p, nr2 = -r * r), c0 .. c1, x fastest: fn(centre, buffer) with each one's chunk.
// `axis` (RAC3's and Deadlocked's capsule): a box above p is as near as its side.
template <class G = Hooks, class Fn>
void tree_chunks(uint32_t tree, const L3& p, float nr2, const int32_t c0[3], const int32_t c1[3], bool axis, ChunkBufs& bufs, Fn&& fn) {
    auto source = query_tree<G>(tree, true);
    const L3 base{static_cast<float>(c0[0] << 12), static_cast<float>(c0[1] << 12), static_cast<float>(c0[2] << 12)};
    L3 corner = base;
    uint32_t k = 0;
    bufs.clear_head(0);
    for (int32_t cz = c0[2];; ++cz) {
        corner.y = base.y;
        for (int32_t cy = c0[1];; ++cy) {
            corner.x = base.x;
            for (int32_t cx = c0[0];; ++cx) {
                const L3 far{qadd(corner.x, 4096.0f), qadd(corner.y, 4096.0f), qadd(corner.z, 4096.0f)};
                const L3 cl{vmin(vmax(corner.x, p.x), far.x), vmin(vmax(corner.y, p.y), far.y), vmin(vmax(corner.z, p.z), far.z)};
                const L3 centre{qadd(corner.x, 2048.0f), qadd(corner.y, 2048.0f), qadd(corner.z, 2048.0f)};
                const L3 d = sub3(cl, axis ? L3{p.x, p.y, vmax(p.z, cl.z)} : p);
                const L3 dq = mul3(d, d);
                if (neg(qmadd(qmadd(qadd(nr2, dq.x), 1.0f, dq.y), 1.0f, dq.z))) {
                    if (const auto cell = source.cell(cx, cy, cz); present(cell)) {
                        const uint32_t b = k++ & 1;
                        fetch_cell(bufs, b, tree, cell);
                        fn(centre, b);
                    }
                }
                corner.x = qadd(corner.x, 4096.0f);
                if (cx == c1[0]) break;
            }
            corner.y = qadd(corner.y, 4096.0f);
            if (cy == c1[1]) break;
        }
        corner.z = qadd(corner.z, 4096.0f);
        if (cz == c1[2]) break;
    }
}

// segment_collide's lists, laid out as the original's at 0x70003000 .. 0x70003fff: each axis's crossings (0x200 bytes an axis), the
// merged list (t, packed cell) at +0x800. A long segment overflows one into the next, and leaves words later code may read: its
// image starts as the scratchpad's words and is written there too.
struct SegmentLists {
    static constexpr uint32_t kBase = 0x70003000u, kBytes = 0x1000u;
    uint32_t w[kBytes / 4];
    bool through = false;
    // (past the scratchpad's end, which a segment of 255 crossings or more reaches: the list's end, where the original reads what is
    // not there)
    uint32_t get(uint32_t a) const {
        const uint32_t o = a - kBase;
        return o < kBytes ? w[o >> 2] : 0x3f800000u;
    }
    void set(uint32_t a, uint32_t v) {
        const uint32_t o = a - kBase;
        if (o >= kBytes) return;
        w[o >> 2] = v;
        if (through) ww(a, v);
    }
    uint32_t get_byte(uint32_t a) const { return (get(a & ~3u) >> ((a & 3u) * 8)) & 0xffu; }
    void set_byte(uint32_t a, uint32_t v) {
        const uint32_t sh = (a & 3u) * 8;
        set(a & ~3u, (get(a & ~3u) & ~(0xffu << sh)) | ((v & 0xffu) << sh));
    }
    void load() {
        for (uint32_t i = 0; i < kBytes / 4; ++i) w[i] = rw(kBase + i * 4);
        through = true;
    }
};

}  // namespace detail

template <class G>
class Collide {
public:
    using L3 = vu::L3;

    // `start` and `end`: x, y, z. `rec`: what the query's owner leaves in the contact ring when it hits a moby that asks for it
    // (11 words, RAC1 9), or null. RAC1 0x1efc70, RAC2 0x2d3c80, RAC3 0x3f8448, Deadlocked 0x53dc70
    static int32_t segment(const float start[3], const float end[3], uint32_t flags, uint32_t ignore, const uint32_t* rec);
    // Returns 1 and the hit block, or 0. With flag 0x40 (from RAC2): the count of the entries written to the triangle list.
    // RAC1 0x1f0d60, RAC2 0x2d4ce0, RAC3 0x3f9498, Deadlocked 0x53ec88
    static int32_t sphere(const float pos[3], float radius, uint32_t flags, uint32_t ignore);
    // `pos`: the bottom sphere's centre. RAC1 0x1f19a0, RAC2 0x2d59d0, RAC3 0x3fa2d8, Deadlocked 0x53faa8
    static int32_t capsule(const float pos[3], float radius, float height, uint32_t flags, uint32_t ignore);
    // The count of the mobys listed. RAC1 0x1f2868, RAC2 0x2d68b8, RAC3 0x3fb1d0, Deadlocked 0x5415a8
    static int32_t mobys_in_sphere(const float pos[3], float radius, uint32_t flags, uint32_t ignore, const uint32_t* rec);
    // `list_end` (RAC3 and Deadlocked): not 0, every triangle touched written downwards from there (0x40 bytes each, 64 at most) and
    // their count returned. RAC1 0x1f3170, RAC2 0x2d71e0, RAC3 0x3fbaf8, Deadlocked 0x542280
    static int32_t sphere_mesh(const float pos[3], float radius, uint32_t list_end = 0);

    // A cached copy has the same chunk order, including paired vertex reads.
    template <class Mesh>
    static int32_t sphere_mesh_from(const Mesh& mesh, const float pos[3], float radius, uint32_t list_end = 0);

    // the contact registers (the oracle clears them; a run put back with the memory puts them back too)
    static detail::Contact& contact_registers() {
        if constexpr (requires { G::contact_registers(); }) return G::contact_registers();
        static detail::Contact c;
        return c;
    }

private:
    // A native pool may own these words while the record in RAM is just its image.
    static uint32_t query_stamp(uint32_t m) {
        if constexpr (requires { G::query_stamp(m); }) return G::query_stamp(m);
        else return detail::rw(m + G::kStamp);
    }
    static void set_query_stamp(uint32_t m, uint32_t value) {
        if constexpr (requires { G::set_query_stamp(m, value); }) G::set_query_stamp(m, value);
        else detail::ww(m + G::kStamp, value);
    }
    static uint32_t pose_key(uint32_t m) {
        if constexpr (requires { G::pose_key(m); }) return G::pose_key(m);
        else return detail::rw(m + G::kPoseKey);
    }

    static constexpr int kGame = G::kGame;
    static constexpr bool kLists = kGame >= 2;
    static constexpr bool kJointMatrices = kGame == 4;  // a moby keeps its joints' matrices (+0x58): no posing, no cache

    // The flags as each game tests them. Deadlocked turned bit 0x10 round (a triangle may ask to be skipped by default) and moved
    // "both sides" to 0x1000
    static uint32_t query_flags(uint32_t flags) { return kGame == 4 ? flags ^ 0x10u : flags; }
    static constexpr uint32_t kSkipFlags = kGame == 4 ? 0x90u : 0x80u;
    static constexpr uint32_t kBothSides = kGame == 4 ? 0x1000u : 0x10u;
    static constexpr uint32_t kTypeMask = kGame == 4 ? 0xfu : 0x1fu;
    static bool skip_triangle(uint32_t flags, uint32_t tf) {
        return (flags & kSkipFlags & tf) != 0 || ((flags & 0x20) != 0 && (((flags >> 8) ^ tf) & kTypeMask) == 0);
    }

    static uint32_t moby_scale_address(uint32_t m) { return kGame == 4 ? m + 0x70 : m + 0x2c; }
    // (from RAC2 the sign of the primitives' word: the triangles are off)
    static bool triangles_off(uint32_t m) { return kGame >= 2 && static_cast<int32_t>(detail::rw(m + G::kPrimsOff)) < 0; }

    // The grid of the mobys: 64 x 64 cells of 16 units, (u16 first, 8 bits count) and the lists of u16 ids
    static uint32_t cell_count(uint32_t cell) {
        return kGame == 1 ? static_cast<uint32_t>(detail::rsb(cell + 2)) : detail::rb(cell + 2);
    }
    struct CellTargets {
        uint32_t id, last, mobys;
        std::span<const uint32_t> extra;
        bool next(uint32_t& m) {
            if (id != last) {
                m = (detail::rh(id) << 8) + mobys;
                id += 2;
            } else {
                if (extra.empty()) return false;
                m = extra.front();
                extra = extra.subspan(1);
            }
            return true;
        }
    };
    template <class Fn>
    static bool each_moby(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint32_t ignore, Fn&& fn,
                          std::span<const uint32_t> extra = {}) {
        const uint32_t grid = G::at(G::kGrid), mobys = detail::rw(G::at(G::kMobysPtr));
        uint32_t cursor = 0x70003800u;
        for (uint32_t y = y0;; ++y) {
            for (uint32_t x = x0;; ++x, cursor += 8) {
                const uint32_t c = grid + (x << 2) + (y << 8);
                const uint32_t first = (detail::rh(c) << 5) + grid + 0x4000, last = first + cell_count(c) * 2;
                CellTargets targets{first, last, mobys, extra};
                uint32_t m;
                while (targets.next(m)) {
                    if (m != ignore && !fn(m, cursor)) return false;
                }
                if (x == x1) break;
            }
            if (y == y1) break;
            // A pose that spills the cell-list pointer needs the last pair
            // of each row too. Other pose callbacks keep their existing argument.
            if constexpr (requires { G::kPoseSavesCursor; }) {
                if constexpr (G::kPoseSavesCursor) cursor += 8;
            }
        }
        return true;
    }

    // The joint positions of the moby being tested, and the original's cache of the last eight poses
    struct Joints {
        uint32_t from = detail::kSpr;
        bool posed = kJointMatrices;
        uint32_t a3 = 0;  // $a3, which the original keeps beside a cache entry's key
        const detail::ChunkBufs* bufs = nullptr;
        uint32_t word(uint32_t a) const { return !posed && bufs != nullptr ? bufs->spr_word(a) : detail::rw(a); }
        uint32_t address(int32_t joint) const {
            return kJointMatrices ? from + (static_cast<uint32_t>(joint) << 6) + 0x30 : from + (static_cast<uint32_t>(joint) << 4);
        }
        L3 position(int32_t joint) const {
            const uint32_t a = address(joint);
            return L3{vu::flt(word(a)), vu::flt(word(a + 4)), vu::flt(word(a + 8))};
        }
        void pose(uint32_t m, uint32_t count, uint32_t cursor) {
            if constexpr (kJointMatrices) {
                from = detail::rw(m + 0x58);
            } else {
                if (count == 0) return;
                const uint32_t hit = G::at(G::kHit), key = pose_key(m);
                const uint32_t keys = detail::rw(hit + 8), positions = detail::rw(hit + 4);
                for (uint32_t i = 0; i < 8; ++i) {
                    if (detail::rw(keys + i * 8) == key) {
                        from = positions + i * 0x800;
                        return;
                    }
                }
                const uint32_t slot = detail::rw(hit + 0xc);
                detail::ww(hit + 0xc, (slot + 1) & 7);
                detail::ww(keys + slot * 8, key);
                detail::ww(keys + slot * 8 + 4, a3);
                a3 = G::pose(m, static_cast<int32_t>(count), positions + (slot << 11), cursor);
                from = detail::kSpr;
                posed = true;
            }
        }
    };

    // A moby's place: position (1024ths), rotation rows, scale
    struct Place {
        L3 at, r0, r1, r2;
        float scale;
        explicit Place(uint32_t m)
            : at(vu::muls(detail::rl3(m + 0x10), 1024.0f)), r0(detail::rl3(m + 0xc0)), r1(detail::rl3(m + 0xd0)), r2(detail::rl3(m + 0xe0)),
              scale(detail::rf(moby_scale_address(m))) {}
        L3 rotate(const L3& v) const { return vu::madds(vu::madds(vu::muls(r0, v.x), r1, v.y), r2, v.z); }
        L3 world(const L3& v) const { return vu::madds(rotate(v), at, 1.0f); }
    };
    // The collision data's vertices (s16 x 4 each) turned and scaled into `verts` (from the moby's position), in pairs
    static void moby_vertices(uint32_t base, uint32_t bytes, const Place& pl, const L3& lo, const L3& hi, detail::Verts& verts,
                              uint32_t* a3, uint32_t segment_moby = 0) {
        using namespace vu;
        const L3 s0 = muls(pl.r0, pl.scale), s1 = muls(pl.r1, pl.scale), s2 = muls(pl.r2, pl.scale);
        const auto transform = [&](uint32_t i) {
            const L3 v = detail::rs3(base + i * 8);
            return madds(madds(muls(s0, v.x), s1, v.y), s2, v.z);
        };
        const L3* cached = nullptr;
        if constexpr (requires { G::segment_vertices(segment_moby, base, bytes, pl, transform); }) {
            if (segment_moby) cached = G::segment_vertices(segment_moby, base, bytes, pl, transform);
        }
        uint32_t i = 0;
        for (int32_t left = static_cast<int32_t>(bytes); left > 0; left -= 0x10) {
            for (uint32_t h = 0; h < 2; ++h, ++i) {
                const L3 w = cached ? cached[i] : transform(i);
                const L3 below = sub3(w, lo), above = sub3(hi, w);
                const uint32_t oc = (neg(below.x) ? 1u : 0u) | (neg(above.x) ? 2u : 0u) | (neg(below.y) ? 0x100u : 0u) |
                                    (neg(above.y) ? 0x200u : 0u) | (neg(below.z) ? 0x10000u : 0u) | (neg(above.z) ? 0x20000u : 0u);
                verts.put(i, w, oc);
                if (h == 0 && a3 != nullptr) *a3 = oc & 2u;
            }
        }
    }

    // A primitive's record, 0x20 bytes from the collision data's +0x10: +0 s8 type, +2 s16 sets (bit 1 hits, bit 0 the other set; < 0
    // the last), +4 a joint, two s16 joints or a height, +0xc a radius, +0x10 a point, +0x1c its radius.
    // fn(record's end, type) for each one on and in the set asked for; false stops
    template <class Fn>
    static bool each_primitive(Query query, const Joints& joints, uint32_t m, uint32_t col, uint32_t flags, Fn&& fn) {
        const int32_t want = (flags & 4) == 0 ? 2 : 1;
        uint32_t off = detail::rw(m + G::kPrimsOff);
        int32_t sets = 0;
        for (uint32_t r = col + 0x10; sets >= 0; r += 0x20, off >>= 1) {
            sets = detail::rsh(r + 2);
            if ((off & 1) != 0 || (want & sets) == 0) continue;
            const int32_t type = detail::rsb(r);
            if constexpr (requires { G::jointless(query, m, col, type, sets, flags); }) {
                if (joints.from == detail::kSpr && !joints.posed && type != 1 && type != 3)
                    G::jointless(query, m, col, type, sets, flags);
            }
            if (!fn(r, type)) return false;
        }
        return true;
    }

    // the nearest point of a triangle's edges to `p` (all from its first corner) when `p` is outside it; s7 .. s9: the edges' signs
    static L3 edge_point(const L3& p, const L3& e2, const L3& e3, float s7, float s8) {
        using namespace vu;
        L3 a{}, b{};
        if (neg(s7)) b = add3(e2, kZero);
        else if (neg(s8)) a = add3(e3, kZero);
        else {
            a = add3(e2, kZero);
            b = add3(e3, kZero);
        }
        const L3 d = sub3(p, a);
        b = sub3(b, a);
        const float t = clamp01(qadd(0.0f, qdiv(hsum(mul3(d, b)), hsum(mul3(b, b)))));
        return madds(add3(kZero, a), b, t);
    }

    // The contact ring (64 records of 0x40 bytes): `rec`'s words for a moby flagged 0x4000. `index` (the segment's): its last word
    static void leave_contact(uint32_t m, const L3& point, float w, const uint32_t* rec, uint32_t index, bool index_given);
    static bool same_contact(uint32_t m, const uint32_t* rec, uint32_t& merged);

    struct TriList;
    static void finish(const detail::Contact& c, uint32_t moby, uint32_t flags, const L3& pushed, float w);
    static int32_t from_inside(const L3& p, const L3& centre, float inner, float r, uint32_t moby, uint32_t flags);
};

}  // namespace RAC_PS2_NS::collision

#include <rac/collision/collide_impl.h>

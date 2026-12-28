// tests/collision: every query of rac::collision on a made-up level tree, mobys (meshes, primitives, joints) and hero mesh.
//   collision_test <game>                              the results' hash against the one recorded when the run below passed
//   collision_test <game> <image> <address> [cases] [seed]  each query also by the original routine in the image (the game's level
//                                                      code, or a whole RAM dump at 0), on the same memory: the answer, the hit block,
//                                                      the lists, the contact ring, the mobys' fields, the joint cache and the contact's registers compared
#include <rac/collision/collide.h>
#include <rac/ps2/ee_interpreter.h>
#include <rac/ps2/ps2_fpu.h>

#include <array>
#include <cfenv>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
// the DMA to the scratchpad, all the routines use of the hardware
namespace {
std::map<uint32_t, uint32_t> g_hw;
}
uint32_t hw_read32(uint32_t a) { return g_hw.count(a) != 0 ? g_hw[a] : 0; }
void hw_write32(uint32_t a, uint32_t v) {
    g_hw[a] = v;
    if (a != 0x1000d400u || (v & 0x100u) == 0) return;
    const uint32_t from = g_hw[0x1000d410u] & ~15u, to = g_hw[0x1000d480u] & 0x3ff0u, n = g_hw[0x1000d420u] & 0xffffu;
    for (uint32_t i = 0; i < n * 4; ++i) ee_write<uint32_t>(0x70000000u + ((to + i * 4) & 0x3fffu), ee_read<uint32_t>(from + i * 4));
    g_hw[a] = v & ~0x100u;
}
}  // namespace RAC_PS2_NS

using namespace RAC_PS2_NS;
namespace col = RAC_PS2_NS::collision;

namespace {

struct Random {
    uint64_t s;
    uint32_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        uint64_t x = s ^ (s >> 33);
        x *= 0xff51afd7ed558ccdull;
        return static_cast<uint32_t>(x >> 32);
    }
    uint32_t below(uint32_t n) { return static_cast<uint32_t>((static_cast<uint64_t>(next()) * n) >> 32); }
    int32_t range(int32_t a, int32_t b) { return a + static_cast<int32_t>(below(static_cast<uint32_t>(b - a + 1))); }
    float real(float a, float b) { return a + (b - a) * (static_cast<float>(next() >> 8) / 16777216.0f); }
    bool chance(uint32_t percent) { return below(100) < percent; }
};

constexpr uint32_t kTree = 0x00a00000, kMobys = 0x00c00000, kData = 0x00c10000, kCache = 0x00d00000, kKeys = 0x00d04000,
                   kTris = 0x00d08000, kMeshList = 0x00d11000, kRec = 0x00d12000, kArgs = 0x00d12100, kMesh = 0x00d20000;
constexpr uint32_t kMobyCount = 48;

// the stand-in for a game's joint posing: positions made from the moby's key, left where the original's are
uint32_t pose_stand_in(uint32_t key, int32_t count, uint32_t to) {
    Random r{key * 977ull + 5};
    for (int32_t i = 0; i < count; ++i)
        for (uint32_t a = 0; a < 4; ++a) {
            const float v = a == 3 ? 1.0f : r.real(-1500.0f, 1500.0f);
            ee_write<float>(0x70000000u + static_cast<uint32_t>(i) * 16 + a * 4, v);
            ee_write<float>(to + static_cast<uint32_t>(i) * 16 + a * 4, v);
        }
    return 0x1234;
}

template <class Base>
struct Layout : Base {
    static constexpr bool kPoseSavesCursor = Base::kGame == 1;
    inline static std::vector<uint32_t> cursors;
    static uint32_t pose(uint32_t m, int32_t count, uint32_t to, uint32_t cursor) {
        if constexpr (kPoseSavesCursor) cursors.push_back(cursor);
        return pose_stand_in(ee_read<uint32_t>(m + Base::kPoseKey), count, to);
    }
};

// Hide both offsets from the query code while keeping the same fixture,
// including the joint cache and the hashes of all four kinds of grid query.
template <class G>
struct WithAccessors : G {
    static uint32_t query_stamp(uint32_t m) { return ee_read<uint32_t>(m + G::kStamp); }
    static void set_query_stamp(uint32_t m, uint32_t v) { ee_write<uint32_t>(m + G::kStamp, v); }
    static uint32_t pose_key(uint32_t m) { return ee_read<uint32_t>(m + G::kPoseKey); }

    // A view whose cell may supply the already fetched words.
    struct Tree {
        uint32_t base;
        uint32_t data[col::detail::ChunkBufs::kWords];
        struct Cell {
            uint32_t word;
            const uint32_t* words;
        };
        Cell cell(int32_t x, int32_t y, int32_t z) {
            const uint32_t w = col::detail::tree_cell(base, x, y, z);
            if (!w || (x & 1)) return {w, nullptr};
            const uint32_t src = (base + (w >> 8)) & ~15u;
            for (uint32_t i = 0; i < (w & 255) * 4; ++i) data[i] = ee_read<uint32_t>(src + i * 4);
            return {w, data};
        }
    };
    static Tree tree(uint32_t address, bool used) { return Tree{used ? address : 0, {}}; }
    static col::detail::Contact& contact_registers() {
        static col::detail::Contact c;
        return c;
    }
    template <class Place, class Transform>
    static const col::vu::L3* segment_vertices(uint32_t, uint32_t, uint32_t bytes, const Place&, Transform transform) {
        static col::vu::L3 cache[256];
        if (bytes > sizeof(cache) / sizeof(*cache) * 8) return nullptr;
        for (uint32_t i = 0; i < ((bytes + 15) & ~15u) / 8; ++i) cache[i] = transform(i);
        return cache;
    }

private:
    using G::kStamp;
    using G::kPoseKey;
};

struct Originals {
    uint32_t segment, sphere, capsule, mobys, mesh, pose, list_full, gp;
};
constexpr Originals kOriginals[5] = {{},
                                     {0x1efc70, 0x1f0d60, 0x1f19a0, 0x1f2868, 0x1f3170, 0x2531e0, 0, 0x166c00},
                                     {0x2d3c80, 0x2d4ce0, 0x2d59d0, 0x2d68b8, 0x2d71e0, 0x30b358, 0, 0x1aeff0},
                                     {0x3f8448, 0x3f9498, 0x3fa2d8, 0x3fb1d0, 0x3fbaf8, 0x43c028, 0x4388a0, 0x1dc8b0},
                                     {0x53dc70, 0x53ec88, 0x53faa8, 0x5415a8, 0x542280, 0, 0x588cc0, 0x22597f}};

void w8(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
void w16(uint32_t a, int32_t v) { ee_write<uint16_t>(a, static_cast<uint16_t>(v)); }
void w32(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }
void wfl(uint32_t a, float v) { ee_write<float>(a, v); }

void triangle(Random& r, uint32_t at, uint32_t verts) {
    for (uint32_t k = 0; k < 3; ++k) w8(at + k, r.below(verts));
    w8(at + 3, r.next() & (r.chance(50) ? 0x0f : 0x9f));
}

// cells 6 .. 21 of each axis (24 to 88 units), some without a row, a column or a chunk
void make_tree(Random& r) {
    constexpr uint32_t first = 6, n = 16;
    uint32_t next = kTree + 4 + n * 2;
    const auto align = [&](uint32_t a) { next = (next + a - 1) & ~(a - 1); };
    w16(kTree, first);
    w16(kTree + 2, n);
    for (uint32_t z = 0; z < n; ++z) {
        if (r.chance(6)) {
            w16(kTree + 4 + z * 2, 0);
            continue;
        }
        align(4);
        const uint32_t yn = next;
        w16(kTree + 4 + z * 2, static_cast<int32_t>((yn - kTree) >> 2));
        next += 4 + n * 4;
        w16(yn, first);
        w16(yn + 2, n);
        for (uint32_t y = 0; y < n; ++y) {
            if (r.chance(6)) {
                w32(yn + 4 + y * 4, 0);
                continue;
            }
            const uint32_t xn = next;
            w32(yn + 4 + y * 4, xn - kTree);
            next += 4 + n * 4;
            w16(xn, first);
            w16(xn + 2, n);
        }
    }
    for (uint32_t z = 0; z < n; ++z) {
        const uint32_t zl = ee_read<uint16_t>(kTree + 4 + z * 2);
        for (uint32_t y = 0; zl != 0 && y < n; ++y) {
            const uint32_t yl = ee_read<uint32_t>(kTree + zl * 4 + 4 + y * 4);
            for (uint32_t x = 0; yl != 0 && x < n; ++x) {
                const uint32_t to = kTree + yl + 4 + x * 4;
                if (r.chance(40)) {
                    w32(to, 0);
                    continue;
                }
                align(16);
                const uint32_t c = next, verts = 3 + r.below(10), tris = 1 + r.below(8), quads = r.below(tris + 1);
                w8(c, tris);
                w8(c + 1, 0);
                w8(c + 2, verts);
                w8(c + 3, quads);
                for (uint32_t i = 0; i < verts; ++i) {
                    const auto unit = [&](uint32_t bits, int32_t shift) { return static_cast<uint32_t>(r.range(-2300, 2300) >> shift) & ((1u << bits) - 1); };
                    const uint32_t vx = unit(10, 6), vy = unit(10, 6), vz = unit(12, 4);
                    w32(c + 4 + i * 4, vx | vy << 10 | vz << 20);
                }
                uint32_t t = c + 4 + verts * 4;
                for (uint32_t i = 0; i < tris; ++i, t += 4) triangle(r, t, verts);
                for (uint32_t i = 0; i < quads; ++i, ++t) w8(t, r.below(verts));
                next = t;
                align(16);
                w32(to, (c - kTree) << 8 | ((next - c) >> 4));
            }
        }
    }
}

template <class G>
void make_mobys(Random& r) {
    constexpr int kGame = G::kGame;
    uint32_t data = kData;
    std::vector<std::vector<uint16_t>> cells(64 * 64);
    for (uint32_t i = 0; i < kMobyCount; ++i) {
        const uint32_t m = kMobys + i * 0x100;
        float at[3];
        for (float& v : at) v = r.real(26.0f, 86.0f);
        const float scale = r.real(0.4f, 1.8f), reach = r.real(2.0f, 5.0f);
        for (uint32_t a = 0; a < 3; ++a) {
            wfl(m + a * 4, (at[a] + r.real(-0.5f, 0.5f)) * 1024.0f);
            wfl(m + 0x10 + a * 4, at[a]);
        }
        wfl(m + 0xc, reach * 1024.0f);
        wfl(kGame == 4 ? m + 0x70 : m + 0x2c, scale);
        w16(m + 0x34, r.chance(60) ? 0x4000 : 0);
        // a rotation (two angles, by the tangents of their halves: the same floats on every host)
        const float yaw = r.real(-3.0f, 3.0f), tilt = r.chance(50) ? 0.0f : r.real(-1.0f, 1.0f);
        const float cy = (1.0f - yaw * yaw) / (1.0f + yaw * yaw), sy = 2.0f * yaw / (1.0f + yaw * yaw);
        const float ct = (1.0f - tilt * tilt) / (1.0f + tilt * tilt), st = 2.0f * tilt / (1.0f + tilt * tilt);
        const float rows[3][3] = {{cy, sy, 0.0f}, {-sy * ct, cy * ct, st}, {sy * st, -cy * st, ct}};
        for (uint32_t k = 0; k < 3; ++k)
            for (uint32_t a = 0; a < 3; ++a) wfl(m + 0xc0 + k * 16 + a * 4, rows[k][a]);
        const uint32_t joints = r.below(7), col = data;
        const uint32_t verts = r.chance(65) ? 2 * (2 + r.below(8)) : 0, tris = verts != 0 ? 1 + r.below(10) : 0;
        const uint32_t prims = verts == 0 || r.chance(50) ? 1 + r.below(5) : 0;
        w16(col, static_cast<int32_t>(joints));
        w16(col + 2, static_cast<int32_t>(joints != 0 && r.chance(80) ? joints : 0));
        w32(col + 4, prims * 0x20);
        w32(col + 8, tris * 4);
        w32(col + 0xc, verts * 8);
        uint32_t p = col + 0x10;
        for (uint32_t k = 0; k < prims; ++k, p += 0x20) {
            const uint32_t type = 1 + r.below(4);
            w8(p, type);
            w16(p + 2, static_cast<int32_t>(1 + r.below(3)) | (k + 1 == prims ? -0x8000 : 0));
            if (type == 2) w32(p + 4, r.below(std::max(joints, 1u)));
            else if (type == 3) wfl(p + 4, r.real(100.0f, 2500.0f));
            else w16(p + 4, static_cast<int32_t>(r.below(std::max(joints, 1u)))), w16(p + 6, static_cast<int32_t>(r.below(std::max(joints, 1u))));
            wfl(p + 0xc, r.real(100.0f, 1200.0f));
            for (uint32_t a = 0; a < 3; ++a) wfl(p + 0x10 + a * 4, r.real(-1500.0f, 1500.0f));
            wfl(p + 0x1c, r.real(100.0f, 1200.0f));
        }
        for (uint32_t k = 0; k < verts; ++k, p += 8) {
            for (uint32_t a = 0; a < 3; ++a) w16(p + a * 2, r.range(-2000, 2000));
            w16(p + 6, r.range(0, 100));
        }
        for (uint32_t k = 0; k < tris; ++k, p += 4) triangle(r, p, verts);
        data = (p + 31) & ~15u;
        w32(m + G::kCollision, r.chance(4) ? 0 : col);
        w32(m + G::kPrimsOff, (r.chance(30) ? 1u << r.below(5) : 0u) | (r.chance(12) ? 0x80000000u : 0u));
        w32(m + G::kStamp, 0);
        w8(m + G::kContactSlot, 0xff);
        if constexpr (kGame == 4) {
            w32(m + 0x58, data);
            for (uint32_t j = 0; j < 8; ++j, data += 64)
                for (uint32_t a = 0; a < 4; ++a) wfl(data + 0x30 + a * 4, r.real(-1500.0f, 1500.0f));
        } else {
            w32(m + G::kPoseKey, 0x100 + r.below(24));
        }
        for (uint32_t y = static_cast<uint32_t>(at[1] - reach - 1) >> 4; y <= static_cast<uint32_t>(at[1] + reach + 1) >> 4; ++y)
            for (uint32_t x = static_cast<uint32_t>(at[0] - reach - 1) >> 4; x <= static_cast<uint32_t>(at[0] + reach + 1) >> 4; ++x)
                cells[y * 64 + x].push_back(static_cast<uint16_t>(i));
    }
    uint32_t to = G::kGrid + 0x4000;
    for (uint32_t c = 0; c < 64 * 64; ++c) {
        to = (to + 31) & ~31u;
        w16(G::kGrid + c * 4, static_cast<int32_t>((to - G::kGrid - 0x4000) >> 5));
        w16(G::kGrid + c * 4 + 2, static_cast<int32_t>(cells[c].size()));
        for (const uint16_t id : cells[c]) {
            w16(to, id);
            to += 2;
        }
    }
}

void make_mesh(Random& r) {
    constexpr uint32_t chunks = 60;
    w32(kMesh, chunks);
    uint32_t data = kMesh + 0x10 + chunks * 0x10;
    for (uint32_t i = 0; i < chunks; ++i) {
        const uint32_t e = kMesh + 0x10 + i * 0x10, verts = 2 * (2 + r.below(8)), tris = 1 + r.below(12);
        int32_t c[3];
        for (uint32_t a = 0; a < 3; ++a) w16(e + a * 2, c[a] = r.range(40 * 64, 56 * 64));
        w16(e + 6, 300);
        w8(e + 8, tris);
        w16(e + 0xa, static_cast<int32_t>(verts));
        w32(e + 0xc, data);
        for (uint32_t k = 0; k < verts; ++k, data += 8) {
            for (uint32_t a = 0; a < 3; ++a) w16(data + a * 2, c[a] + r.range(-170, 170));
            w16(data + 6, r.range(0, 100));
        }
        for (uint32_t k = 0; k < tris; ++k, data += 4) triangle(r, data, verts);
        data = (data + 15) & ~15u;
    }
}

struct Region {
    const char* name;
    uint32_t at, size;
};
using State = std::vector<std::vector<uint8_t>>;
State save(const std::vector<Region>& rs) {
    State s;
    for (const Region& r : rs) {
        s.emplace_back(r.size);
        ee_copy_out(s.back().data(), r.at, r.size);
    }
    return s;
}
void restore(const std::vector<Region>& rs, const State& s) {
    for (size_t i = 0; i < rs.size(); ++i) ee_copy_in(rs[i].at, s[i].data(), rs[i].size);
}

uint64_t mix(uint64_t h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

// what the no-image run must give (recorded when the same cases passed against the four games' own code)
constexpr uint64_t kExpected[5] = {0, 0x12a6eecbd7e7aac2ull, 0xbad61d7154337a0dull, 0xeba93a15e1d151daull, 0x144be04d3c3a395bull};
constexpr uint32_t kCases = 4000;

template <class B, class Service = Layout<B>>
int run(const char* image, uint32_t image_at, uint32_t cases, uint64_t seed) {
    using G = Layout<B>;
    using C = col::Collide<Service>;
    constexpr int kGame = G::kGame;
    constexpr const Originals& o = kOriginals[kGame];
    if (image != nullptr) {
        std::ifstream f(image, std::ios::binary);
        std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
        if (b.empty() || image_at + b.size() > 0x02000000u) {
            std::printf("%s: not an image\n", image);
            return 2;
        }
        ee_copy_in(image_at, b.data(), b.size());
    }
    Random r{seed};
    make_tree(r);
    make_mobys<G>(r);
    make_mesh(r);
    const uint32_t hit = G::kHit;
    for (uint32_t i = 0; i < 0x80; i += 4) w32(hit + i, 0);
    w32(hit, kTree);
    w32(hit + 4, kCache);
    w32(hit + 8, kKeys);
    w32(G::kMobysPtr, kMobys);
    w32(G::kHeroMeshPtr, kMesh);
    for (uint32_t i = 0; i < 8; ++i) w32(kKeys + i * 8, 0xffffffffu), w32(kKeys + i * 8 + 4, 0);
    for (uint32_t i = 0; i < 64 * 64; i += 4) w32(G::kContacts + i, 0);
    uint32_t tri_list = kTris, tri_size = 0x8000;
    if constexpr (kGame == 2) tri_list = G::kTriList, tri_size = 0x1000;
    if constexpr (kGame >= 3) w32(G::kTriListPtr, kTris);
    const std::vector<Region> regions = {{"hit", hit, 0x80},           {"list", G::kMobyList, 0x200}, {"contacts", G::kContacts, 0x1000},
                                         {"mobys", kMobys, 0x4000},    {"cache", kCache, 0x4000},     {"keys", kKeys, 0x40},
                                         {"triangles", tri_list, tri_size}, {"mesh list", kMeshList - 0x1000, 0x1000}, {"spr", 0x70000000u, 0x4000}};
    EeInterpreter ee;
    std::vector<std::pair<uint32_t, uint32_t>> log;
    std::vector<uint32_t> original_cursors;
    ee.set_write_log(&log);
    if (o.pose != 0)
        ee.set_hook(o.pose, [&](EeCpu& c) {
            if constexpr (G::kPoseSavesCursor) original_cursors.push_back(c.r32(25));  // $t9 at the call
            pose_stand_in(ee_read<uint32_t>(c.r32(4) + G::kPoseKey), c.s32(5), c.r32(6));
            c.set32(7, 0x1234);
        });
    if (o.list_full != 0) ee.set_hook(o.list_full, [](EeCpu&) {});

    const char* const names[5] = {"segment", "sphere", "capsule", "mobys_in_sphere", "sphere_mesh"};
    uint32_t hits[5]{}, done[5]{}, bad = 0, mobys_hit = 0, compared = 0, lanes = 0;
    uint64_t hash = 0xcbf29ce484222325ull;
    for (uint32_t n = 0; n < cases; ++n) {
        const uint32_t what = r.below(5);
        float p[4], q[4];
        const bool to_moby = r.chance(60);
        const uint32_t target = kMobys + r.below(kMobyCount) * 0x100;
        for (uint32_t a = 0; a < 3; ++a) {
            p[a] = what == 4 ? r.real(38.0f, 58.0f) : to_moby ? ee_read<float>(target + 0x10 + a * 4) + r.real(-3.0f, 3.0f) : r.real(22.0f, 90.0f);
            q[a] = r.chance(70) ? p[a] + r.real(-8.0f, 8.0f) : r.real(22.0f, 90.0f);
        }
        if (what == 0 && r.chance(3)) std::memcpy(q, p, sizeof q);                     // no length
        if (what == 0 && r.chance(6)) p[r.below(3)] = r.real(0.5f, 1023.0f);           // a long one
        if (r.chance(2)) p[r.below(3)] = r.chance(50) ? -0.5f : 1023.9f;               // out of the world
        if (what != 0 && r.chance(4) && to_moby) for (uint32_t a = 0; a < 3; ++a) p[a] = ee_read<float>(target + 0x10 + a * 4);
        p[3] = q[3] = 1.0f;
        // (a query no wider than its list of the level's chunks holds, 128: the original runs off the scratchpad there too)
        const float radius = r.chance(1) ? 0.0f : r.chance(4) ? r.real(8.0f, what == 2 || (what == 1 && kGame == 1) ? 9.0f : 13.0f) : r.real(0.1f, 3.0f), height = r.chance(2) ? 0.0f : r.real(0.2f, 4.0f);
        uint32_t flags = 0;
        for (const uint32_t bit : {1u, 2u, 4u, 8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x1000u, 0x2000u})
            if (r.chance(bit == 1 || bit == 2 ? 22 : bit == 8 || bit == 0x40 ? 15 : 35)) flags |= bit;
        if ((flags & 0x20) != 0) flags |= r.below(16) << 8;
        const uint32_t ignore = r.chance(50) ? target : 0;
        uint32_t rec[11];
        for (uint32_t& w : rec) w = r.below(8);
        const bool with_rec = r.chance(70);
        const uint32_t list_end = kGame >= 3 && r.chance(40) ? kMeshList : 0;
        for (uint32_t i = 0; i < 11; ++i) w32(kRec + i * 4, rec[i]);
        for (uint32_t i = 0; i < 4; ++i) wfl(kArgs + i * 4, p[i]), wfl(kArgs + 16 + i * 4, q[i]);

        // (more crossings than its lists hold: the original runs off the scratchpad)
        uint32_t crossings = 0;
        for (uint32_t a = 0; a < 3; ++a) crossings += static_cast<uint32_t>(std::abs(static_cast<int32_t>(p[a] / 4.0f) - static_cast<int32_t>(q[a] / 4.0f)));
        const bool compare = image != nullptr && !(what == 0 && crossings >= 250);
        State before, theirs;
        int32_t theirs_ret = 0;
        const uint32_t rec_at = with_rec ? kRec : 0;
        original_cursors.clear();
        G::cursors.clear();
        if (compare) {
            before = save(regions);
            log.clear();
            ee.cpu().fpr[12] = radius;
            ee.cpu().fpr[13] = height;
            bool ok = false;
            switch (what) {
            case 0: ok = ee.call(o.segment, {kArgs, kArgs + 16, flags, ignore, rec_at}, o.gp); break;
            case 1: ok = ee.call(o.sphere, {kArgs, flags, ignore}, o.gp); break;
            case 2: ok = ee.call(o.capsule, {kArgs, flags, ignore}, o.gp); break;
            case 3: ok = ee.call(o.mobys, {kArgs, flags, ignore, rec_at}, o.gp); break;
            default: ok = ee.call(o.mesh, {kArgs, list_end}, o.gp); break;
            }
            if (!ok) {
                std::printf("case %u, %s: the original stopped: %s\n", n, names[what], ee.error().c_str());
                return 1;
            }
            theirs_ret = ee.cpu().s32(2);
            for (const auto& [at, size] : log) {
                bool known = at >= 0x01f00000u && at < 0x02000000u;  // (its stack)
                for (const Region& g : regions) known |= at >= g.at && at + size <= g.at + g.size;
                if (!known && bad++ < 8) std::printf("case %u, %s: the original writes %08x, not compared\n", n, names[what], at);
            }
            theirs = save(regions);
            restore(regions, before);
        }
        const auto contact = C::contact_registers();
        int32_t ret = 0;
        const uint32_t* const rp = with_rec ? rec : nullptr;
        switch (what) {
        case 0: ret = C::segment(p, q, flags, ignore, rp); break;
        case 1: ret = C::sphere(p, radius, flags, ignore); break;
        case 2: ret = C::capsule(p, radius, height, flags, ignore); break;
        case 3: ret = C::mobys_in_sphere(p, radius, flags, ignore, rp); break;
        default: ret = C::sphere_mesh(p, radius, list_end); break;
        }
        ++done[what];
        hits[what] += ret != 0 ? 1 : 0;
        mobys_hit += what < 3 && ret != 0 && ee_read<uint32_t>(hit + 0x18) >= kMobys ? 1 : 0;
        const State mine = save(regions);
        hash = mix(hash, &ret, 4);
        for (size_t i = 0; i + 1 < regions.size(); ++i) hash = mix(hash, mine[i].data(), mine[i].size());
        if (image != nullptr && !compare) C::contact_registers() = contact;
        if (!compare) continue;
        ++compared;
        std::string why;
        if (ret != theirs_ret) why = " returns " + std::to_string(ret) + ", the original " + std::to_string(theirs_ret);
        if (original_cursors != G::cursors) why += " different pose cursor ($t9)";
        for (size_t i = 0; i + 1 < regions.size(); ++i) {
            for (uint32_t b = 0; b < regions[i].size; b += 4) {
                uint32_t x, y;
                std::memcpy(&x, mine[i].data() + b, 4);
                std::memcpy(&y, theirs[i].data() + b, 4);
                if (x == y) continue;
                if (i == 5 && (b & 4) != 0) continue;  // (the cache entry's second word: $a3, which nothing reads)
                // the fourth lanes the originals leave with what the register had before (outcodes, the last list's normal): nothing
                // reads them
                const bool left_over = (i == 0 && (b == 0x3c || (kGame >= 3 && (b == 0x2c || b == 0x4c)))) || (i == 6 && kGame == 2 && (b & 0xf) == 0xc) ||
                                       ((i == 6 || i == 7) && kGame >= 3 && (b & 0x3f) == 0x2c);
                if (left_over) {
                    ++lanes;
                    continue;
                }
                char t[96];
                std::snprintf(t, sizeof t, " %s+%x %08x/%08x", regions[i].name, b, x, y);
                if (why.size() < 400) why += t;
            }
        }
        // the contact's registers, which the next query may store (vf25 .. vf29)
        const auto& c = C::contact_registers();
        const col::vu::L3* const lanes3[5] = {&c.point, &c.normal, &c.a, &c.b, &c.c};
        for (int i = 0; i < 5; ++i)
            if (std::memcmp(ee.vu0().vf[25 + i].f, lanes3[i], 12) != 0) why += " vf" + std::to_string(25 + i);
        if (!why.empty() && bad++ < 8) std::printf("case %u, %s(flags %x, r %g, ignore %x):%s\n", n, names[what], flags, static_cast<double>(radius), ignore, why.c_str());
        restore(regions, theirs);  // (the next one from the original's state)
    }
    for (int i = 0; i < 5; ++i) std::printf("  %-16s %6u queries, %6u with a result\n", names[i], done[i], hits[i]);
    std::printf("  %u of the hits on a moby\n", mobys_hit);
    if (image != nullptr)
        std::printf("game %d: %u queries compared, %u differ from the original (%u leftover lanes not counted)\n", kGame, compared, bad, lanes);
    std::printf("game %d: hash 0x%016" PRIx64 "\n", kGame, hash);
    if (image == nullptr && hash != kExpected[kGame]) {
        std::printf("game %d: expected 0x%016" PRIx64 "\n", kGame, kExpected[kGame]);
        return 1;
    }
    return bad != 0 ? 1 : 0;
}

// A host-owned target has no grid id. Include it once even when the query
// spans several cells, and let the host handle the hit before the ring does.
struct ExtraTarget : Layout<col::Rac1> {
    inline static constexpr uint32_t objects[] = {kMobys};
    inline static unsigned calls = 0;
    inline static bool consume = true;
    static std::span<const uint32_t> extra_targets(col::Query query, uint32_t, bool record) {
        if (query == col::Query::Segment && !record) return {};
        return objects;
    }
    static bool consume_contact(uint32_t m, const uint32_t* rec) {
        if (m == kMobys && rec[5] == 8) ++calls;
        return consume;
    }
};

int extra_target_test() {
    using G = ExtraTarget;
    using C = col::Collide<G>;
    const float p[] = {32, 32, 32}, start[] = {29, 32, 32}, end[] = {35, 32, 32};
    uint32_t record[12]{};
    record[5] = 8;
    w32(G::kMobysPtr, kMobys);
    for (unsigned i = 0; i < 3; ++i) {
        wfl(kMobys + i * 4, p[i] * 1024);
        wfl(kMobys + 0x10 + i * 4, p[i]);
        wfl(kMobys + 0xc0 + i * 20, 1);
    }
    wfl(kMobys + 0xc, 2048);
    wfl(kMobys + 0x2c, 1);
    w16(kMobys + 0x34, 0x4000);
    w8(kMobys + G::kContactSlot, 255);
    w32(kMobys + G::kCollision, kData);
    w32(kData + 4, 32);
    w8(kData + 0x10, 1);
    w16(kData + 0x12, 0x8003);
    wfl(kData + 0x2c, 1024);
    if (C::segment(start, end, 1, 0, nullptr) || C::segment(start, end, 1, kMobys, record)) return 1;
    if (C::segment(start, end, 1, 0, record) != 1 || G::calls != 1) return 2;
    if (C::mobys_in_sphere(p, 2, 0, kMobys, record) != 0 || G::calls != 1) return 3;
    if (C::mobys_in_sphere(p, 2, 0, 0, record) != 1 || G::calls != 2) return 4;
    if (ee_read<uint32_t>(G::kHit + 0x14) || ee_read<uint8_t>(kMobys + G::kContactSlot) != 255) return 5;
    G::consume = false;
    if (C::segment(start, end, 1, 0, record) != 1 || G::calls != 3) return 6;
    if (C::mobys_in_sphere(p, 2, 0, 0, record) != 1 || G::calls != 4) return 7;
    return ee_read<uint32_t>(G::kHit + 0x14) == 2 && ee_read<uint8_t>(kMobys + G::kContactSlot) == 1 ? 0 : 8;
}

}  // namespace

int main(int argc, char** argv) {
    const int game = argc > 1 ? std::atoi(argv[1]) : 0;
    const char* image = argc > 3 ? argv[2] : nullptr;
    const uint32_t at = argc > 3 ? static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 16)) : 0;
    const uint32_t cases = argc > 4 ? static_cast<uint32_t>(std::strtoul(argv[4], nullptr, 10)) : kCases;
    const uint64_t seed = argc > 5 ? std::strtoull(argv[5], nullptr, 10) : 1;
    init_memory();
    ps2fpu::enter_ee_rounding();  // (as the games run this code)
    if (game == 1 && argc == 3 && std::strcmp(argv[2], "--extra-target") == 0) return extra_target_test();
    if (game == 1 && argc == 3 && std::strcmp(argv[2], "--accessors") == 0)
        return run<col::Rac1, WithAccessors<Layout<col::Rac1>>>(nullptr, 0, cases, seed);
    switch (game) {
    case 1: return run<col::Rac1>(image, at, cases, seed);
    case 2: return run<col::Rac2>(image, at, cases, seed);
    case 3: return run<col::Rac3>(image, at, cases, seed);
    case 4: return run<col::Deadlocked>(image, at, cases, seed);
    default: std::printf("collision_test <game 1..4> [<image> <its address, hex> [cases] [seed]]\n"); return 2;
    }
}

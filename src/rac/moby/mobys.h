#pragma once
// rac/moby/mobys.h: the four games' mobys in their lists, one copy (docs/shared-moby.md), on a game's layout G (layout.h):
//
//   grid_move                   which cells of the level's grid a moby is in (the collision queries look mobys up there)
//   group_first, group_next     the members of a moby group
//   set_add, set_remove         a small set of mobys, by number
//   node_unlink, retire_children  the nodes and the children a moby holds
//   place, place_kept           a moby's matrix and place from its angles, its position and its pose, and its cells
//   place_by_matrix             Deadlocked's second one, from a matrix already there
//
// RAC1's hand-written ones (rac1's ovl/ovl_24_25.cpp, moby_classes.cpp, weapon_fx.cpp), with what the others changed. They work on the
// game's records in EE memory and leave there what the originals leave. On a thread in the EE's float mode.
#include <rac/math/vu.h>
#include <rac/moby/layout.h>

#include <algorithm>
#include <cstdint>

namespace RAC_PS2_NS::moby {

namespace detail {
inline uint32_t rb(uint32_t a) { return ee_read<uint8_t>(a); }
inline uint32_t rh(uint32_t a) { return ee_read<uint16_t>(a); }
inline int32_t rsh(uint32_t a) { return ee_read<int16_t>(a); }
inline uint32_t rw(uint32_t a) { return ee_read<uint32_t>(a); }
inline void wb(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
inline void wh(uint32_t a, uint32_t v) { ee_write<uint16_t>(a, static_cast<uint16_t>(v)); }
inline void ww(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }
inline math::Vec4 rq(uint32_t a) { return {ee_read<float>(a), ee_read<float>(a + 4), ee_read<float>(a + 8), ee_read<float>(a + 12)}; }
inline void wq(uint32_t a, const math::Vec4& v) {
    ee_write<float>(a, v.x), ee_write<float>(a + 4, v.y), ee_write<float>(a + 8, v.z), ee_write<float>(a + 12, v.w);
}
inline void copy_blocks(uint32_t to, uint32_t from, int32_t blocks) {  // (one at least, as the original)
    for (int32_t n = std::max(blocks, 1) * 4; n > 0; --n, to += 8, from += 8) ee_write<uint64_t>(to, ee_read<uint64_t>(from));
}
// a cell against packed cells x0 y0 x1 y1, signed bytes; 0x7f7f8080's rows hold none
inline bool outside(uint32_t x, uint32_t y, uint32_t cells) {
    const auto less = [](uint32_t a, uint32_t b) { return static_cast<int8_t>(a) < static_cast<int8_t>(b); };
    return less(x, cells) || less(y, cells >> 8) || less(cells >> 16, x) || less(cells >> 24, y);
}
}  // namespace detail

inline constexpr int64_t kNoCells = static_cast<int32_t>(0x80807f7fu);  // the cells of a moby out of the grid

template <class G>
class Mobys {
public:
    static uint32_t moby_at(uint32_t number) { return detail::rw(G::at(G::kMobysPtr)) + (number << 8); }

    // --- the grid's blocks
    static void blocks_free(uint32_t first, int32_t count);
    static int32_t blocks_take(int32_t count);  // a run of 1, 2, 4 .. blocks at a multiple of its size
    // The moby leaves the cells it had (kCells) that `cells` has not, and enters those it had not. `cells`: x0, y0, x1, y1 from the
    // low byte; negative (as 64 bits): none, kNoCells.
    static void grid_move(uint32_t moby, int64_t cells);

    // --- a group's members. `which`: the live ones, all, the dead ones (a1 and a2 of the originals: 0 0, 1 0, 1 1; 0 1 finds none)
    // `out`: the member, or 0 and the answer -1 at the end. One walk at a time, its place in kWalk.
    static int32_t group_first(uint32_t& out, int32_t group, int32_t a, int32_t b);
    static int32_t group_next(uint32_t& out, uint32_t current, int32_t a, int32_t b);

    // --- sets: s16 how many, then the mobys' numbers
    static void set_add(uint32_t moby, uint32_t set, int32_t most);
    static void set_remove(uint32_t moby, uint32_t set);

    // --- what a moby holds
    static void node_unlink(uint32_t moby, uint32_t node);  // out of its list (the next at +8) and its 0x40 bytes cleared
    template <class Retire>
    static void retire_children(uint32_t moby, Retire&& retire) {  // `retire(child)`: the game's own (docs/shared-moby.md)
        if (detail::rw(moby + G::kChildrenLive) == 0) return;
        for (int32_t i = 0; i < static_cast<int32_t>(detail::rw(moby + G::kChildCount)); ++i) {
            const uint32_t slot = moby + G::kChildren + static_cast<uint32_t>(i) * 4;
            if (const uint32_t child = detail::rw(slot); child != 0) {
                // A bridge may also need the live cursor for a nested stack spill.
                if constexpr (requires { retire(child, slot, i); }) retire(child, slot, i);
                else retire(child);
                detail::ww(slot, 0);
            }
        }
        detail::ww(moby + G::kChildrenLive, 0);
    }

    // --- a moby's matrix (+0xc0) from its angles, its place (+0: its pose's root in 1/1024, w its radius) and its cells
    static void place(uint32_t moby) { place_moby(moby, false); }
    static void place_kept(uint32_t moby) requires(G::kGame != 4) { place_moby(moby, true); }  // the matrix stays
    static void place_by_matrix(uint32_t moby) requires(G::kGame == 4);

private:
    // Only the low half of the pose key changes when placing a moby.
    static uint16_t pose_count(uint32_t m) {
        if constexpr (requires { G::pose_count(m); }) return static_cast<uint16_t>(G::pose_count(m));
        else return ee_read<uint16_t>(m + G::kMoves);
    }
    static void set_pose_count(uint32_t m, uint16_t value) {
        if constexpr (requires { G::set_pose_count(m, value); }) G::set_pose_count(m, value);
        else detail::wh(m + G::kMoves, value);
    }

    static void place_moby(uint32_t moby, bool kept);
    static void place_moby_4(uint32_t moby);
    static uint32_t walk_to(uint32_t entry);
    static bool wanted(uint32_t moby, int32_t a, int32_t b) {
        const bool dead = (detail::rb(moby + 0x20) & 0x80) != 0;
        return a != 0 ? b == 0 || dead : b == 0 && !dead;
    }
};

template <class G>
void Mobys<G>::blocks_free(uint32_t first, int32_t count) {
    const uint32_t used = G::at(G::kBlocksUsed);
    do {
        const uint32_t at = used + (first >> 3), old = detail::rb(at), now = old & ~(1u << (first & 7));
        if (now == old) return;  // (free already: the original's trap)
        detail::wb(at, now);
        ++first;
    } while (--count > 0);
}

template <class G>
int32_t Mobys<G>::blocks_take(int32_t count) {
    uint32_t at = G::at(G::kBlocksUsed);
    const uint64_t run = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>((1u << (count & 31)) - 1u)));
    const uint32_t step = static_cast<uint32_t>(count) & 63u;
    for (int32_t first = 0;; at += 4, first += 32) {
        const uint64_t word = detail::rw(at);
        if (word == 0xffffffffu) continue;
        uint64_t bits = run;
        int32_t bit = 0;
        while ((word & bits) != 0) bits <<= step, bit += count;  // (one past the word's end is "free" too, as in the original)
        if (bit == 32) continue;
        detail::ww(at, static_cast<uint32_t>(word | bits));
        return first + bit;
    }
}

template <class G>
void Mobys<G>::grid_move(uint32_t moby, int64_t to) {
    using namespace detail;
    const uint32_t grid = G::at(G::kGrid), blocks = grid + 0x4000;
    const uint32_t cells = static_cast<uint32_t>(to), had = rw(moby + G::kCells);
    uint32_t number;
    if constexpr (G::kId != 0) number = rw(moby + G::kId);
    else number = (moby - rw(G::at(G::kMobysPtr))) >> 8;
    // every cell of the moby's that `other` has not
    const auto each = [&](uint32_t x0, uint32_t y, uint32_t other, auto&& f) {
        for (uint32_t x = x0;;) {
            if (outside(x, y, other)) f(grid + x * 4 + (y << 8));
            if (x != rb(moby + G::kCells + 2)) {
                ++x;
                continue;
            }
            if (y == rb(moby + G::kCells + 3)) return;
            x = rb(moby + G::kCells), ++y;
        }
    };
    if (static_cast<int32_t>(had) >= 0)
        each(had & 0xff, (had >> 8) & 0xff, cells, [&](uint32_t cell) {
            uint32_t p = blocks + (rh(cell) << 5);
            const uint32_t end = p + rb(cell + 2) * 2;
            while (p != end && rh(p) != number) p += 2;
            if (p == end) return;  // (not there: the original's trap)
            wh(p, rh(end - 2)), wh(end - 2, 0);
            const uint32_t left = rb(cell + 2) - 1, size = rb(cell + 3);
            wb(cell + 2, left);
            if (left != 0 && (size == 1 || static_cast<int32_t>(size * 8 - 4 - left) <= 0)) return;
            const uint32_t old = rh(cell), half = size >> 1;  // half its blocks do
            blocks_free(old, static_cast<int32_t>(size));
            wh(cell, 0), wb(cell + 3, half);
            if (half == 0) return;
            const uint32_t now = static_cast<uint32_t>(blocks_take(static_cast<int32_t>(half)));
            wh(cell, now);
            copy_blocks(blocks + (now << 5), blocks + (static_cast<uint32_t>(static_cast<int16_t>(old)) << 5), static_cast<int8_t>(half));
        });
    ww(moby + G::kCells, cells);
    if (to < 0) return;
    each(cells & 0xff, (cells >> 8) & 0xff, had, [&](uint32_t cell) {
        const uint32_t size = rb(cell + 3), count = rb(cell + 2);
        if (size == 0 || static_cast<int32_t>(size * 16 - count) <= 0) {  // full: twice its blocks
            const uint32_t old = rh(cell), twice = std::max(size * 2, 1u);
            wb(cell + 3, twice);
            wh(cell, static_cast<uint32_t>(blocks_take(static_cast<int32_t>(twice))));
            if (size != 0) {
                blocks_free(old, static_cast<int32_t>(size));
                copy_blocks(blocks + (rh(cell) << 5), blocks + (old << 5), static_cast<int32_t>(rb(cell + 3) >> 1));
            }
        }
        wb(cell + 2, count + 1);
        wh(blocks + count * 2 + (rh(cell) << 5), number);
    });
}

// The walk is at `entry` of a list: its moby
template <class G>
uint32_t Mobys<G>::walk_to(uint32_t entry) {
    const uint32_t walk = G::at(G::kWalk), number = detail::rh(entry) & 0x7fffu, moby = moby_at(number);
    detail::ww(walk, entry), detail::wh(walk + 4, number), detail::ww(walk + 8, moby);
    return moby;
}

template <class G>
int32_t Mobys<G>::group_first(uint32_t& out, int32_t group, int32_t a, int32_t b) {
    out = 0;
    if (group < 0 || ee_read<int32_t>(G::at(G::kLastGroup)) < group) return -1;
    const uint32_t walk = G::at(G::kWalk), list = detail::rw(G::at(G::kGroups) + static_cast<uint32_t>(group) * 4);
    detail::ww(walk + 8, 0), detail::ww(walk, list);
    if (list == 0) return -1;
    out = walk_to(list);
    return wanted(out, a, b) ? 0 : group_next(out, out, a, b);
}

template <class G>
int32_t Mobys<G>::group_next(uint32_t& out, uint32_t current, int32_t a, int32_t b) {
    const uint32_t walk = G::at(G::kWalk);
    out = 0;
    uint32_t entry = detail::rw(walk);
    if (current == detail::rw(walk + 8)) {
        if (detail::rsh(entry) < 0) return -1;
    } else {  // another moby than the walk's: from its group's start to it
        const uint32_t group = detail::rb(current + 0x21);
        if (ee_read<int32_t>(G::at(G::kLastGroup)) < static_cast<int32_t>(group)) return -1;
        entry = detail::rw(G::at(G::kGroups) + group * 4);
        detail::ww(walk + 8, 0), detail::ww(walk, entry);
        if (entry == 0) return -1;
        for (;; entry += 2) {
            const uint32_t moby = walk_to(entry);
            if (detail::rsh(entry) < 0) return -1;
            if (moby == current) break;
        }
    }
    do {
        entry += 2;
        out = walk_to(entry);
        if (wanted(out, a, b)) return 0;
    } while (detail::rsh(entry) >= 0);
    out = 0;
    return -1;
}

template <class G>
void Mobys<G>::set_add(uint32_t moby, uint32_t set, int32_t most) {
    const int32_t number = static_cast<int32_t>((moby - moby_at(0)) << 8) >> 16, count = detail::rsh(set);
    for (int32_t i = 1; i <= count; ++i)
        if (detail::rsh(set + static_cast<uint32_t>(i) * 2) == number) return;
    if (count >= static_cast<int16_t>(most)) return;
    detail::wh(set, static_cast<uint32_t>(count + 1));
    detail::wh(set + static_cast<uint32_t>(static_cast<int16_t>(count + 1)) * 2, static_cast<uint32_t>(number));
}

template <class G>
void Mobys<G>::set_remove(uint32_t moby, uint32_t set) {  // (the last takes its place)
    const int32_t count = detail::rsh(set);
    for (int32_t i = 1; i <= count; ++i) {
        const uint32_t at = set + static_cast<uint32_t>(i) * 2;
        if (moby_at(static_cast<uint32_t>(detail::rsh(at))) != moby) continue;
        detail::wh(at, detail::rh(set + static_cast<uint32_t>(count) * 2));
        detail::wh(set, static_cast<uint32_t>(count - 1));
        return;
    }
}

template <class G>
void Mobys<G>::node_unlink(uint32_t moby, uint32_t node) {
    if (node == 0) return;
    const uint32_t head = moby + G::kNodes;
    for (uint32_t link = head; detail::rw(link) != 0; link = detail::rw(link) + 8) {
        if (detail::rw(link) != node) continue;
        detail::ww(link, detail::rw(node + 8));
        break;
    }
    if constexpr (G::kGame == 4)
        if (detail::rw(head) == 0) detail::wb(moby + 0x55, detail::rb(moby + 0x55) & 0x7f);
    for (uint32_t i = 0; i < 0x40; i += 8) ee_write<uint64_t>(node + i, 0);
}

template <class G>
void Mobys<G>::place_moby(uint32_t moby, bool kept) {
    if constexpr (G::kGame == 4) return place_moby_4(moby);
    using namespace math::vu;
    using detail::rb, detail::rq, detail::rw, detail::wb, detail::wq;
    if ((rb(moby + 0x20) & 0x80) != 0) return;
    const uint32_t flags = detail::rh(moby + 0x34), cls = rw(moby + 0x24);
    const uint32_t from = rb(moby + G::kAnim + 2), to = rb(moby + G::kAnim + 3);
    const bool stays = kept || (flags & 0x100) != 0;
    math::Mat4 m;
    if (stays) for (uint32_t i = 0; i < 3; ++i) m.r[i] = rq(moby + 0xc0 + i * 16);
    else G::Trig::euler_to_mat3(m, rq(moby + G::kAngles));
    if ((flags & 0x8000) != 0 && (!stays || kept || G::kMirrorKept)) {
        m.r[1].x = qsub(0.0f, m.r[1].x), m.r[1].y = qsub(0.0f, m.r[1].y), m.r[1].z = qsub(0.0f, m.r[1].z);
    }
    for (uint32_t i = 0; i < 3; ++i) wq(moby + 0xc0 + i * 16, m.r[i]);

    const auto root_of = [&](uint32_t anim) { return rw(cls + 0x48 + anim * 4); };  // (an animation's first quadword)
    math::Vec4 root;
    if (from != to) {
        const math::Vec4 a = rq(from == 0xff ? G::at(G::kRootTable) + rb(moby + G::kAnim) * 16 : root_of(from)), b = rq(root_of(to));
        const float t = ee_read<float>(moby + G::kAnim + 4);
        for (int k = 0; k < 4; ++k) (&root.x)[k] = qmsub(qmadd(qmul((&b.x)[k], t), (&a.x)[k], 1.0f), (&a.x)[k], t);
    } else if (from != rb(moby + G::kRootOf)) {
        wb(moby + G::kRootOf, from);
        wq(moby + G::kRoot, root = rq(root_of(from)));
    } else {
        root = rq(moby + G::kRoot);
    }
    const float scale = ee_read<float>(moby + 0x2c);
    const math::Vec4 o{qmul(root.x, scale), qmul(root.y, scale), qmul(root.z, scale), qmul(root.w, scale)}, at = rq(moby + 0x10);
    math::Vec4 p = o;
    for (int k = 0; k < 3; ++k)
        (&p.x)[k] = qmadd(qmadd(qmadd(qmul((&m.r[0].x)[k], o.x), (&m.r[1].x)[k], o.y), (&m.r[2].x)[k], o.z), qmul((&at.x)[k], 1024.0f), 1.0f);
    wq(moby, p);
    set_pose_count(moby, pose_count(moby) + 1);
    if (rw(moby + G::kCollision) == 0) return;
    const uint32_t x = static_cast<uint32_t>(ftoi0(p.x)), y = static_cast<uint32_t>(ftoi0(p.y)), r = static_cast<uint32_t>(ftoi0(p.w));
    const auto cell = [](uint32_t v) { return static_cast<int64_t>((v >> 14) & 0xff); };
    const int64_t cells = cell(x - r) | cell(y - r) << 8 | cell(x + r) << 16 | cell(y + r) << 24;
    if (cells != ee_read<int32_t>(moby + G::kCells) && (cells & 0xc0c0) == 0) grid_move(moby, cells);
}

// Deadlocked's 0x58df58: the root from the pose's record and its blends, the cells from the sums as floats
template <class G>
void Mobys<G>::place_moby_4(uint32_t moby) {
    using namespace math::vu;
    using detail::rb, detail::rq, detail::rw, detail::wb, detail::wq;
    if ((rb(moby + 0x20) & 0x80) != 0) return;
    const uint32_t flags = detail::rh(moby + 0x34);
    math::Mat4 m;
    if ((flags & 0x100) != 0) {
        for (uint32_t i = 0; i < 3; ++i) m.r[i] = rq(moby + 0xc0 + i * 16);
    } else {
        G::Trig::euler_to_mat3(m, rq(moby + G::kAngles));
        if ((flags & 0x8000) != 0) m.r[1].x = qsub(0.0f, m.r[1].x), m.r[1].y = qsub(0.0f, m.r[1].y), m.r[1].z = qsub(0.0f, m.r[1].z);
        for (uint32_t i = 0; i < 3; ++i) wq(moby + 0xc0 + i * 16, m.r[i]);
    }
    math::Vec4 root = rq(moby + G::kRoot);
    if (rb(moby + 0x54) != rb(moby + 0x56)) {  // (and no blend in the frame the pose changes)
        wb(moby + 0x56, rb(moby + 0x54));
        wq(moby + G::kRoot, root = rq(rw(moby + G::kAnim)));
    }
    for (uint32_t b = rw(moby + 0x50); b != 0; b = rw(b + 0x10)) {
        const math::Vec4 to = rq(rw(b));
        const float t = ee_read<float>(b + 0x18);
        for (int k = 0; k < 4; ++k) (&root.x)[k] = qmadd(qmsub(qadd((&root.x)[k], 0.0f), (&root.x)[k], t), (&to.x)[k], t);
    }
    const float scale = ee_read<float>(moby + 0x70);
    const math::Vec4 o{qmul(root.x, scale), qmul(root.y, scale), qmul(root.z, scale), qmul(root.w, scale)}, at = rq(moby + 0x10);
    math::Vec4 p = o;
    for (int k = 0; k < 3; ++k)
        (&p.x)[k] = qmadd(qmadd(qmadd(qmul((&m.r[0].x)[k], o.x), (&m.r[1].x)[k], o.y), (&m.r[2].x)[k], o.z), (&at.x)[k], 1024.0f);
    wq(moby, p);
    set_pose_count(moby, std::min(static_cast<int16_t>(pose_count(moby)) + 1, 0x7fff));
    if (rw(moby + G::kCollision) != 0) {
        const auto cell = [](float v) { return static_cast<int64_t>((static_cast<uint32_t>(ftoi0(v)) >> 14) & 0xff); };
        const int64_t cells = cell(qsub(p.x, p.w)) | cell(qsub(p.y, p.w)) << 8 | cell(qadd(p.x, p.w)) << 16 | cell(qadd(p.y, p.w)) << 24;
        if (cells != static_cast<int64_t>(rw(moby + G::kCells)) && (cells & 0xc0c0) == 0) grid_move(moby, cells);
    }
    if ((rb(moby + 0x55) & 0xa0) != 0) G::placed(moby);
}

// Deadlocked's 0x58aed0
template <class G>
void Mobys<G>::place_by_matrix(uint32_t moby) requires(G::kGame == 4) {
    using namespace math::vu;
    using detail::rb, detail::rq, detail::rw, detail::wb, detail::wq;
    if ((rb(moby + 0x20) & 0x80) != 0) return;
    math::Vec4 root = rq(moby + G::kRoot);
    if (rb(moby + 0x54) != rb(moby + 0x56)) {
        wb(moby + 0x56, rb(moby + 0x54));
        wq(moby + G::kRoot, root = rq(rw(moby + G::kAnim)));
    }
    for (uint32_t b = rw(moby + 0x50); b != 0; b = rw(b + 0x10)) {
        const math::Vec4 to = rq(rw(b));
        const float t = ee_read<float>(b + 0x18);
        for (int k = 0; k < 4; ++k) (&root.x)[k] = qadd((&root.x)[k], qmul(qsub((&to.x)[k], (&root.x)[k]), t));
    }
    const float scale = ee_read<float>(moby + 0x70);
    const math::Vec4 r0 = rq(moby + 0xc0), r1 = rq(moby + 0xd0), r2 = rq(moby + 0xe0), at = rq(moby + 0x10);
    const math::Vec4 o{qmul(root.x, scale), qmul(root.y, scale), qmul(root.z, scale), qmul(root.w, scale)};
    math::Vec4 p = o;
    for (int k = 0; k < 3; ++k)
        (&p.x)[k] = qadd(qmadd(qmadd(qmul((&r0.x)[k], o.x), (&r1.x)[k], o.y), (&r2.x)[k], o.z), qmul((&at.x)[k], 1024.0f));
    set_pose_count(moby, pose_count(moby) + 1);
    wq(moby, p);
    if (rw(moby + G::kCollision) == 0) return;
    const uint32_t x = static_cast<uint32_t>(ftoi0(p.x)), y = static_cast<uint32_t>(ftoi0(p.y)), r = static_cast<uint32_t>(ftoi0(p.w));
    const auto cell = [](uint32_t v) { return (v >> 14) & 0xff; };
    const uint32_t cells = cell(x - r) | cell(y - r) << 8 | cell(x + r) << 16 | cell(y + r) << 24;
    if (cells != rb(moby + G::kCells) && (cells & 0xc0c0) == 0) grid_move(moby, static_cast<int32_t>(cells));  // (a byte: as it is)
}

extern template class Mobys<Rac1>;
extern template class Mobys<Rac2>;
extern template class Mobys<Rac3>;
extern template class Mobys<Deadlocked>;

}  // namespace RAC_PS2_NS::moby

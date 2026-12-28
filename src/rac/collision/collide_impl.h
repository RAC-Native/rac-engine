#pragma once
// rac/collision/collide_impl.h: collide.h's queries (included by it). The operations keep the original's order: a float sum made in
// another order is another number, and the games' physics stand on these.

#include <cstdint>
#include <bit>

namespace RAC_PS2_NS::collision {

template <class G>
bool Collide<G>::same_contact(uint32_t m, const uint32_t* rec, uint32_t& merged) {
    using namespace detail;
    merged = 0;
    const int32_t old = rsb(m + G::kContactSlot);
    if (old < 0) return false;
    const uint32_t o = G::at(G::kContacts) + static_cast<uint32_t>(old) * 64;
    if (rw(o + G::kContactMoby) != m) return false;
    const int32_t newer = static_cast<int32_t>(rw(o + 0x2c) - rec[7]);
    if constexpr (kGame == 1) return newer > 0;  // (the moby's own record is a stronger one: kept)
    if (newer < 0) {
        merged = rw(o + 0x24);
        return false;
    }
    ww(o + 0x24, rec[5] | rw(o + 0x24));
    return true;
}

template <class G>
void Collide<G>::leave_contact(uint32_t m, const L3& point, float w, const uint32_t* rec, uint32_t index, bool index_given) {
    using namespace detail;
    uint32_t merged = 0;
    if (same_contact(m, rec, merged)) return;
    const uint32_t hit = G::at(G::kHit), slot = rw(hit + 0x14);
    ww(hit + 0x14, (slot + 1) & 0x3f);
    const uint32_t c = G::at(G::kContacts) + slot * 64;
    wb(m + G::kContactSlot, slot);
    wq(c, point, w);
    for (uint32_t i = 0; i < (kGame == 1 ? 9u : 10u); ++i) ww(c + 0x10 + i * 4, rec[i]);
    if constexpr (kGame >= 2) ww(c + 0x24, rec[5] | merged);
    ww(c + G::kContactMoby, m);
    if (index_given) ww(c + (kGame == 1 || kGame == 4 ? 0x38 : 0x3c), index);
}

// The triangles and primitives touched, one by one (flag 0x40)
template <class G>
struct Collide<G>::TriList {
    uint32_t base = 0, to = 0, left = 0;
    bool on = false, full = false;
    explicit TriList(uint32_t flags) {
        if constexpr (kGame >= 2) {
            on = (flags & 0x40) != 0;
            if (!on) return;
            if constexpr (kGame == 2) base = G::at(G::kTriList);
            else base = detail::rw(G::at(G::kTriListPtr));
            to = base;
            left = 0x8000;
        }
    }
    int32_t count() const { return static_cast<int32_t>((to - base) >> 6); }
    // RAC2: 64 entries, the last one written again; RAC3 and Deadlocked: 512, then the query gives up and returns 0
    bool room() {
        if constexpr (kGame >= 3) {
            if (left == 0) full = true;
            else left -= 0x40;
        }
        return !full;
    }
    void triangle(const detail::Contact& c, uint32_t flags, uint32_t moby) {
        using namespace detail;
        if (!room()) return;
        const float k = kFrom1024;
        wq(to, muls(c.a, k), kGame >= 3 ? flt(flags) : 0.0f);
        wq(to + 0x10, muls(c.b, k), kGame >= 3 ? flt(moby) : 0.0f);
        wq(to + 0x20, muls(c.c, k), 0.0f);
        wq(to + 0x30, c.normal, kGame >= 3 ? qmul(1.0f, hsum(mul3(c.normal, c.normal))) : 0.0f);
        to += 0x40;
        if constexpr (kGame == 2) to = std::min(to, base + 0xfc0);
    }
    // a primitive: its centre and radius, or (type 3 and up) its axis's two ends
    void primitive(int32_t type, const L3& centre, float radius, const L3& a, const L3& b, uint32_t moby) {
        using namespace detail;
        if (!room()) return;
        const float k = kFrom1024;
        const bool axis = type > 2;
        wq(to, muls(axis ? a : centre, k), qmul(radius, k));
        wq(to + 0x10, axis ? muls(b, k) : kZero, 0.0f);
        ww(to + 0x1c, moby);
        wq(to + 0x20, kZero, 0.0f);
        wq(to + 0x30, kZero, 0.0f);
        to += 0x40;
    }
};

// The nearest contact written: the registers' point and triangle in units, the pushed-out position given
template <class G>
void Collide<G>::finish(const detail::Contact& c, uint32_t moby, uint32_t flags, const L3& pushed, float w) {
    Hit h;
    h.moby = moby;
    h.flags = flags;
    detail::put(h.point, c.point);
    detail::put(h.pushed, pushed, w);
    detail::put(h.normal, c.normal);
    detail::put(h.tri[0], c.a);
    detail::put(h.tri[1], c.b);
    detail::put(h.tri[2], c.c);
    G::store_hit(G::at(G::kHit), h, kHitAll);
}

// (RAC3's sphere, Deadlocked's sphere and capsule) the query's centre inside a primitive, whose push would have no direction: the
// contact is made at once from the primitive's centre, its normal from there to the query's
template <class G>
int32_t Collide<G>::from_inside(const L3& p, const L3& centre, float inner, float r, uint32_t moby, uint32_t flags) {
    using namespace detail;
    L3 n = sub3(p, centre);
    const float q = qrsqrt(1.0f, hsum(mul3(n, n)));
    const float outer = qmul(qadd(inner, r), kFrom1024);
    const L3 c = muls(centre, kFrom1024);
    inner = qmul(inner, kFrom1024);
    n = muls(n, q);
    Hit h;
    h.moby = moby;
    h.flags = flags;
    detail::put(h.point, add3(muls(n, inner), c));
    detail::put(h.pushed, add3(muls(n, outer), c));
    detail::put(h.normal, n, outer);
    for (auto& t : h.tri) detail::put(t, kZero, 1.0f);
    G::store_hit(G::at(G::kHit), h, kHitAll);
    return 1;
}

// ---- the segment ----
// The 4-unit cells it passes are listed in order (each axis's crossings merged into (t, packed cell), t = 1 ends them) and, unless
// flags & 1, their triangles tested; then the mobys of the grid's cells along it (only those flagged 0x4000 when flags & 9).
// flags: 1 no level, 2 no primitives, 4 the other set of primitives, 8 only the mobys flagged, 0x20 skip the triangles of type
// flags >> 8, 0x80 skip those flagged so; both sides of a triangle with 0x10 (Deadlocked 0x1000, query_flags); Deadlocked 0x2000: not
// the mobys with triangles. No pushed-out position.
template <class G>
int32_t Collide<G>::segment(const float start[3], const float end[3], uint32_t flags, uint32_t ignore, const uint32_t* rec) {
    using namespace detail;
    flags = query_flags(flags);
    const uint32_t hit = G::at(G::kHit), grid = G::at(G::kGrid);
    const int32_t q0 = static_cast<int32_t>(rw(hit + 0x10));
    const L3 s0f{start[0], start[1], start[2]}, e0f{end[0], end[1], end[2]};
    const L3 mn{vmin(s0f.x, e0f.x), vmin(s0f.y, e0f.y), vmin(s0f.z, e0f.z)}, mx{vmax(s0f.x, e0f.x), vmax(s0f.y, e0f.y), vmax(s0f.z, e0f.z)};
    const L3 ps = muls(s0f, 1024.0f), pe = muls(e0f, 1024.0f);
    const int32_t is[3] = {ftoi0(ps.x), ftoi0(ps.y), ftoi0(ps.z)}, ie[3] = {ftoi0(pe.x), ftoi0(pe.y), ftoi0(pe.z)};
    const auto raw = [](const int32_t (&v)[3]) { return L3{std::bit_cast<float>(v[0]), std::bit_cast<float>(v[1]), std::bit_cast<float>(v[2])}; };
    // (the original loads the end points into two of the contact registers and converts them there, before its first exits)
    Contact& regs = contact_registers();
    regs.b = s0f;
    regs.c = e0f;
    if (q0 < 0) return 0;
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    ww(hit + 0x10, query);
    G::on_query(Query::Segment);
    regs.b = raw(is);
    if (neg(qsub(mn.x, 0.0f)) || neg(qsub(mn.y, 0.0f)) || neg(qsub(mn.z, 0.0f))) return 0;
    const uint32_t tree = rw(hit);
    regs.c = raw(ie);
    if (!(neg(qsub(mx.x, 1024.0f)) && neg(qsub(mx.y, 1024.0f)) && neg(qsub(mx.z, 1024.0f)))) return 0;
    const L3 seg = sub3(pe, ps);
    uint32_t obj = 0, found = 0;
    Contact c = regs;
    float best = 1.0f;
    const auto cell_of = [](int32_t v) { return static_cast<uint32_t>(v) >> 12; };
    const uint32_t c0[3] = {cell_of(is[0]), cell_of(is[1]), cell_of(is[2])}, c1[3] = {cell_of(ie[0]), cell_of(ie[1]), cell_of(ie[2])};
    uint32_t packed = (c0[0] & 0xff) | (c0[1] & 0xff) << 8 | (c0[2] & 0xff) << 16;
    SegmentLists lists;
    ChunkBufs bufs{};
    Verts verts{};
    constexpr uint32_t kMerged = kSpr + 0x3800, kSteps = kSpr + 0x3ffc, kEnd = 0x3f800000u;
    uint32_t crossings = 0;
    for (uint32_t ax = 0; ax < 3; ++ax) crossings += static_cast<uint32_t>(std::abs(static_cast<int32_t>(c1[ax]) - static_cast<int32_t>(c0[ax])));
    const bool long_segment = crossings >= (kGame == 4 ? 80u : 126u);
    if (long_segment) lists.load();
    lists.set(kMerged, 0);
    lists.set(kMerged + 4, packed);
    auto source = query_tree<G>(tree, (flags & 1) == 0);
    if ((flags & 1) == 0) fetch_cell(bufs, 0, tree, source.cell(static_cast<int32_t>(c0[0] & 0xffff), static_cast<int32_t>(c0[1]), static_cast<int32_t>(c0[2])));
    uint32_t list = kMerged;
    if (c0[0] != c1[0] || c0[1] != c1[1] || c0[2] != c1[2]) {
        int32_t total = 0;
        const float sv[3] = {seg.x, seg.y, seg.z}, st[3] = {ps.x, ps.y, ps.z};
        if (!long_segment) lists.set(kSteps, 0);
        for (uint32_t ax = 0; ax < 3; ++ax) {
            const float q = qdiv(1.0f, sv[ax]);
            int32_t a = static_cast<int32_t>(c0[ax]), b = static_cast<int32_t>(c1[ax]), d = 1;
            if (b - a < 0) {
                ++a;
                ++b;
                d = -1;
            }
            uint32_t out = kSpr + 0x3000 + ax * 0x200;
            int32_t room = kGame == 4 ? 0x50 : INT32_MAX;  // (Deadlocked: 79 crossings an axis, the 80th counted and not kept)
            if (a != b) {
                for (a += d;; a += d) {
                    const float t = qmul(qsub(static_cast<float>(a << 12), st[ax]), q);
                    ++total;
                    if (--room <= 0) break;
                    lists.set(out, static_cast<uint32_t>(std::max(std::min(static_cast<int32_t>(bits(t)), 0x3f800000), 0)));
                    out += 4;
                    if (a == b) break;
                }
            }
            lists.set(out, 0x50000000u);
            lists.set_byte(kSteps + ax, static_cast<uint32_t>(d));
        }
        // merged, nearest first: each step moves the packed cell along its axis
        const auto step = [&](uint32_t ax) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(lists.get_byte(kSteps + ax)))) << (ax * 8); };
        const uint32_t dx = step(0), dy = step(1), dz = step(2);
        uint32_t px = kSpr + 0x3000, py = kSpr + 0x3200, pz = kSpr + 0x3400;
        for (; total > 0; --total) {
            const int32_t tx = static_cast<int32_t>(lists.get(px)), ty = static_cast<int32_t>(lists.get(py)), tz = static_cast<int32_t>(lists.get(pz));
            list += 8;
            const bool y_first = ty - tx < 0;
            if (tz - (y_first ? ty : tx) < 0) {
                lists.set(list, static_cast<uint32_t>(tz));
                packed += dz;
                pz += 4;
            } else if (y_first) {
                lists.set(list, static_cast<uint32_t>(ty));
                packed += dy;
                py += 4;
            } else {
                lists.set(list, static_cast<uint32_t>(tx));
                packed += dx;
                px += 4;
            }
            lists.set(list + 4, packed);
        }
    } else if (is[0] == ie[0] && is[1] == ie[1] && is[2] == ie[2]) {
        return 0;
    }
    lists.set(list + 8, kEnd);
    lists.set(list + 0xc, 0);
    if (!long_segment) lists.set(list + 0x10, 0);  // (the look-ahead's word past the end, read and dropped)

    const auto triangles = [&](uint32_t tri, uint32_t tend, auto&& word, const L3& a, const L3& b, const L3& org, uint32_t owner) {
        for (; tri != tend; tri += 4) {
            const uint32_t tw = word(tri), tf = tw >> 24;
            const Verts::Vert &k0 = verts[tw & 0xff], &k1 = verts[(tw >> 8) & 0xff], &k2 = verts[(tw >> 16) & 0xff];
            if ((k0.oc & k1.oc & k2.oc) != 0 || skip_triangle(flags, tf)) continue;
            const L3 v1 = k0.p, e2 = csub3(k1.p, v1), e3 = csub3(k2.p, v1);
            const L3 n = copm(e3, e2);
            const float sn = chsum(cmul3(seg, n));
            const float ds = chsum(cmul3(csub3(v1, a), n)), de = chsum(cmul3(csub3(v1, b), n));
            const float q = qdiv(ds, sn);
            if ((flags & kBothSides) == 0 && (!neg(ds) || !positive(de))) continue;
            if (!neg(flt(bits(ds) ^ bits(de)))) continue;
            if (kGame == 4 && !positive(q)) continue;
            const L3 hp = cmadds(cmuls(csub3(a, v1), 1.0f), seg, q);
            const L3 wv1 = cadd3(v1, org);
            const float s7 = chsum(cmul3(copm(hp, e2), n)), s8 = chsum(cmul3(copm(e3, hp), n));
            const float s9 = chsum(cmul3(copm(csub3(hp, e2), csub3(e3, e2)), n));
            if (neg(s7) || neg(s8) || neg(s9) || !positive(csub(best, q))) continue;
            found = tf + 0x1000;
            obj = owner;
            best = qadd(0.0f, q);
            c = Contact{add3(hp, wv1), add3(n, kZero), add3(kZero, wv1), add3(e2, wv1), add3(e3, wv1)};
        }
    };
    if ((flags & 1) == 0) {
        uint32_t buf = 1;
        for (uint32_t e = kMerged;; e += 8) {
            const uint32_t t = lists.get(e), tnext = lists.get(e + 8), cw = lists.get(e + 4), ncw = lists.get(e + 0xc);
            if (t == kEnd) break;
            if (found != 0 && static_cast<int32_t>(bits(best)) <= static_cast<int32_t>(t)) break;
            buf ^= 1;
            if (tnext != kEnd)
                fetch_cell(bufs, buf ^ 1, tree, source.cell(static_cast<int32_t>(ncw & 0xff), static_cast<int32_t>((ncw >> 8) & 0xff), static_cast<int32_t>(ncw >> 16)));
            const uint32_t nv = bufs.byte(buf, 2);
            if (nv == 0) continue;
            const L3 pin = madds(muls(seg, flt(t)), ps, 1.0f), pout = madds(muls(seg, flt(tnext)), ps, 1.0f);
            const int32_t ci[3] = {static_cast<int32_t>(((cw & 0xff) << 12) + 0x800), static_cast<int32_t>((((cw >> 8) & 0xff) << 12) + 0x800),
                                   static_cast<int32_t>((((cw >> 16) & 0xff) << 12) + 0x800)};
            const L3 org{static_cast<float>(ci[0]), static_cast<float>(ci[1]), static_cast<float>(ci[2])};
            const int32_t ri[3] = {ftoi0(pin.x) - ci[0], ftoi0(pin.y) - ci[1], ftoi0(pin.z) - ci[2]};
            const int32_t ro[3] = {ftoi0(pout.x) - ci[0], ftoi0(pout.y) - ci[1], ftoi0(pout.z) - ci[2]};
            int16_t lo[3], hi[3];
            for (uint32_t k = 0; k < 3; ++k) {
                lo[k] = s16(std::min(ri[k], ro[k]) - 1);
                hi[k] = s16(std::max(ri[k], ro[k]) + 1);
            }
            const L3 a = sub3(ps, org), b = sub3(pe, org);
            chunk_vertices(bufs, buf, lo, hi, verts);
            const auto word = [&bufs, buf](uint32_t at) { return bufs.word(buf, at); };
            const uint32_t t0 = 4 + nv * 4, tend = t0 + bufs.byte(buf, 0) * 4, quads = bufs.byte(buf, 3);
            triangles(t0, tend, word, a, b, org, tree);
            if (quads == 0) continue;
            chunk_quads(bufs, buf, t0, tend, quads);
            triangles(t0, t0 + quads * 4, word, a, b, org, tree);
        }
    }

    // the mobys: the grid's cells (16 units) along the segment, from the cells' list
    obj = 0;
    const float inv2 = qdiv(1.0f, hsum(mul3(seg, seg)));
    const L3 sdir = muls(seg, inv2);
    {
        const auto cell16 = [](uint32_t cw) { return (cw & 0xff) >> 2 | ((cw >> 8) & 0xff) >> 2 << 16; };
        uint32_t cur = cell16(lists.get(kMerged + 4)), out = kMerged + 4;
        lists.set(kMerged, cur);
        for (uint32_t e = kMerged + 8; lists.get(e) != kEnd; e += 8) {
            const uint32_t g = cell16(lists.get(e + 4));
            if (g == cur) continue;
            lists.set(out, g);
            cur = g;
            out += 4;
        }
        lists.set(out, 0xffffffffu);
    }
    const uint32_t mobys = rw(G::at(G::kMobysPtr));
    const auto extra = G::extra_targets(Query::Segment, flags, rec != nullptr);
    Joints joints;
    joints.bufs = &bufs;
    for (uint32_t ce = kMerged;; ce += 4) {
        const uint32_t gv = lists.get(ce);
        if (static_cast<int32_t>(gv) < 0) break;
        const uint32_t cell = grid + (gv >> 8) + ((gv & 0xffff) << 2);
        uint32_t id = (rh(cell) << 5) + grid + 0x4000;
        const uint32_t last = id + cell_count(cell) * 2;
        lists.set(ce, last);
        CellTargets targets{id, last, mobys, extra};
        uint32_t m;
        while (targets.next(m)) {
            if (m == ignore) continue;
            const uint32_t col = rw(m + G::kCollision);
            if ((flags & 9) != 0 && (rh(m + 0x34) & 0x4000) == 0) continue;
            // the segment's nearest point (up to the best hit) to the bounding sphere
            const L3 cm = rl3(m);
            const float rr = qmul(rf(m + 0xc), rf(m + 0xc));
            const float t = vmin(vmax(hsum(mul3(sub3(cm, ps), sdir)), 0.0f), best);
            const L3 np = sub3(madds(add3(kZero, ps), seg, t), cm), nq = mul3(np, np);
            if (col == 0 || positive(qmadd(qmadd(qsub(nq.x, rr), 1.0f, nq.y), 1.0f, nq.z))) continue;
            const uint32_t seen = query_stamp(m);
            set_query_stamp(m, query);
            if (seen == query) continue;
            const uint32_t count = kJointMatrices ? 1 : rh(col + ((flags & 4) == 0 ? 2u : 0u));
            const uint32_t vbytes = rw(col + 0xc);
            if (count != 0) {
                if (((flags & 2) == 0 ? 1u : 0u) == vbytes) continue;
                joints.a3 = query;
                joints.pose(m, count, ce);
            }
            const Place pl(m);
            if (vbytes != 0 && !triangles_off(m)) {
                if (kGame == 4 && (flags & 0x2000) != 0) continue;
                const L3 a = sub3(ps, pl.at), b = sub3(pe, pl.at);
                const L3 lo{vmin(a.x, b.x), vmin(a.y, b.y), vmin(a.z, b.z)}, hi{vmax(a.x, b.x), vmax(a.y, b.y), vmax(a.z, b.z)};
                const uint32_t base = col + rw(col + 4) + 0x10, t0 = base + vbytes;
                moby_vertices(base, vbytes, pl, lo, hi, verts, nullptr, m);
                triangles(t0, t0 + rw(col + 8), tri_word_ee, a, b, pl.at, m);
            }
            if ((flags & 2) != 0 || rw(col + 4) == 0) continue;
            each_primitive(Query::Segment, joints, m, col, flags, [&](uint32_t r, int32_t type) {
                const float sc = pl.scale;
                L3 pc;
                float pw;
                // the point of an axis (from wa, along ax) nearest to where the segment enters the capsule around it
                const auto along = [&](const L3& wa, const L3& ax) {
                    const float rr2 = qmul(qadd(0.0f, pw), qadd(0.0f, pw));
                    const L3 cr = opm(ax, seg), crn = opm(seg, ax), cc = mul3(cr, cr);
                    const L3 m7 = opm(seg, cr), m8 = opm(ax, crn);
                    L3 ent = ps;
                    const L3 par = sub3(cc, L3{1.0f, 1.0f, 1.0f});
                    if (!(neg(par.x) && neg(par.y) && neg(par.z))) {
                        const float len = hsum(cc);
                        const float k7 = hsum(mul3(m7, sub3(ps, wa))), k8 = hsum(mul3(m8, sub3(wa, ps)));
                        const L3 on_ax = madds(add3(kZero, wa), ax, qdiv(k7, len)), on_seg = madds(add3(kZero, ps), seg, qdiv(k8, len));
                        const float al = hsum(mul3(ax, ax)), sl = hsum(mul3(seg, seg));
                        const L3 dd = sub3(on_seg, on_ax), dq = mul3(dd, dd);
                        const float gap = qmadd(qmadd(qadd(qsub(0.0f, rr2), dq.x), 1.0f, dq.y), 1.0f, dq.z);
                        if (!neg(gap)) return false;
                        const L3 ah = muls(ax, qrsqrt(1.0f, al));
                        L3 sh = muls(seg, qrsqrt(1.0f, sl));
                        float cs = hsum(mul3(ah, sh));
                        cs = qsub(1.0f, qmul(cs, cs));
                        const float back = vmax(qadd(0.0f, qdiv(qsub(0.0f, gap), cs)), 0.0f);
                        sh = muls(sh, qsqrt(back));
                        ent = sub3(on_seg, sh);
                        if (neg(hsum(mul3(sub3(ent, ps), seg)))) ent = ps;
                    }
                    const float tt = clamp01(qadd(0.0f, qdiv(hsum(mul3(sub3(ent, wa), ax)), hsum(mul3(ax, ax)))));
                    pc = add3(wa, muls(ax, tt));
                    return true;
                };
                if (type == 1) {  // a sphere
                    pc = add3(pl.rotate(muls(rl3(r + 0x10), sc)), pl.at);
                    pw = qmul(rf(r + 0x1c), sc);
                } else if (type == 2) {  // one on a joint
                    pc = add3(pl.rotate(muls(add3(joints.position(static_cast<int32_t>(rw(r + 4))), rl3(r + 0x10)), sc)), pl.at);
                    pw = qmul(rf(r + 0xc), sc);
                } else if (type == 3 && kGame == 1) {  // an upright cylinder: where the segment enters it (in xy) gives the height
                    pc = add3(pl.rotate(muls(rl3(r + 0x10), sc)), pl.at);
                    pw = qmul(rf(r + 0x1c), sc);
                    const L3 cs = sub3(pc, ps);
                    float a2 = qadd(qmul(seg.x, seg.x), qmul(seg.y, seg.y)), b2 = qadd(qmul(cs.x, seg.x), qmul(cs.y, seg.y));
                    float c2 = qadd(qmul(cs.x, cs.x), qmul(cs.y, cs.y));
                    a2 = vmax(a2, 1.0f / 64.0f);
                    const float rr2 = qmul(pw, pw);
                    float tt = clamp01(qadd(0.0f, qdiv(b2, a2)));
                    const float nx = qsub(qmadd(qadd(0.0f, ps.x), seg.x, tt), pc.x), ny = qsub(qmadd(qadd(0.0f, ps.y), seg.y, tt), pc.y);
                    if (positive(qmadd(qsub(qmul(nx, nx), rr2), 1.0f, qmul(ny, ny)))) return true;
                    b2 = qadd(b2, b2);
                    c2 = qsub(c2, rr2);
                    const float sq = qsqrt(vmax(qsub(qmul(b2, b2), qmul(qmul(4.0f, a2), c2)), 0.0f));
                    b2 = qadd(qsub(0.0f, b2), sq);
                    a2 = qadd(a2, a2);
                    const float h = qmul(rf(r + 4), sc);
                    tt = clamp01(qsub(0.0f, qdiv(b2, a2)));
                    const L3 ent = madds(add3(kZero, ps), seg, tt);
                    pc.z = vmin(vmax(pc.z, ent.z), qadd(pc.z, h));
                } else if (type == 3) {  // a cylinder along the moby's own z axis
                    pw = qadd(0.0f, qmul(rf(r + 0x1c), sc));
                    const L3 wa = madds(pl.rotate(muls(rl3(r + 0x10), sc)), pl.at, 1.0f);
                    if (!along(wa, muls(pl.r2, qmul(rf(r + 4), sc)))) return true;
                } else {  // a capsule between two joints
                    const L3 a = pl.rotate(muls(joints.position(rsh(r + 4)), sc));
                    const L3 ax = sub3(pl.rotate(muls(joints.position(rsh(r + 6)), sc)), a);
                    pw = qmul(rf(r + 0xc), sc);
                    if (!along(add3(a, pl.at), ax)) return true;
                }
                // the sphere (pc, pw): where the segment enters it
                const L3 cs = sub3(pc, ps);
                float a2 = hsum(mul3(seg, seg)), b2 = hsum(mul3(cs, seg)), c2 = hsum(mul3(cs, cs));
                const float rr2 = qmul(pw, pw);
                float tt = clamp01(qadd(0.0f, qdiv(b2, a2)));
                const L3 nn = sub3(madds(add3(kZero, ps), seg, tt), pc), n2 = mul3(nn, nn);
                if (positive(qmadd(qmadd(qsub(n2.x, rr2), 1.0f, n2.y), 1.0f, n2.z))) return true;
                b2 = qadd(b2, b2);
                c2 = qsub(c2, rr2);
                const float sq = qsqrt(vmax(qsub(qmul(b2, b2), qmul(qmul(4.0f, a2), c2)), 0.0f));
                b2 = qadd(qsub(0.0f, b2), sq);
                a2 = qadd(a2, a2);
                tt = clamp01(qsub(0.0f, qdiv(b2, a2)));
                const L3 at = madds(add3(kZero, ps), seg, tt);
                if (!positive(qsub(best, tt))) return true;
                obj = m;
                found = 0u - r;
                best = qadd(0.0f, tt);
                c.normal = add3(kZero, sub3(at, pc));
                c.point = add3(kZero, at);
                return true;
            });
        }
    }
    if (found != 0) {
        c.point = muls(c.point, kFrom1024);
        c.a = muls(c.a, kFrom1024);
        c.b = muls(c.b, kFrom1024);
        c.c = muls(c.c, kFrom1024);
    }
    regs = c;
    if (found == 0) return 0;
    Hit h;
    h.moby = obj;
    h.flags = found;
    put(h.point, c.point);
    put(h.normal, c.normal);
    put(h.tri[0], c.a);
    put(h.tri[1], c.b);
    put(h.tri[2], c.c);
    G::store_hit(G::at(G::kHit), h, kHitMoby | kHitFlags | kHitPoint | kHitNormal | kHitTri);
    if (obj == 0 || rec == nullptr || (rh(obj + 0x34) & 0x4000) == 0 || G::consume_contact(obj, rec)) return 1;
    uint32_t index;
    if constexpr (kGame >= 3) {
        index = rec[10];
    } else {  // the primitive's number, or -1
        const int32_t at = static_cast<int32_t>(found) >= 0 ? -0x20 : static_cast<int32_t>((0u - found) - rw(obj + G::kCollision));
        index = static_cast<uint32_t>(at >> 5);
    }
    leave_contact(obj, c.point, 0.0f, rec, index, true);
    return 1;
}

// ---- the sphere ----
// The level (unless flags & 1), then the mobys, each contact shrinking the radius the next must beat. flags as the segment's, and 0x40
// (from RAC2) everything it touches on the list.
template <class G>
int32_t Collide<G>::sphere(const float pos[3], float radius, uint32_t flags, uint32_t ignore) {
    using namespace detail;
    flags = query_flags(flags);
    const uint32_t hit = G::at(G::kHit);
    const int32_t q0 = static_cast<int32_t>(rw(hit + 0x10));
    if (q0 < 0) return 0;
    if constexpr (kGame >= 2) radius = flt(static_cast<uint32_t>(std::min(static_cast<int32_t>(bits(radius)), 0x41200000)));  // (10 units at most)
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    const L3 p0{pos[0], pos[1], pos[2]};
    const L3 lo0{qsub(p0.x, radius), qsub(p0.y, radius), qsub(p0.z, radius)}, hi0{qadd(p0.x, radius), qadd(p0.y, radius), qadd(p0.z, radius)};
    ww(hit + 0x10, query);
    G::on_query(Query::Sphere);
    const L3 p = muls(p0, 1024.0f);
    const float r = qmul(radius, 1024.0f), rsq = qmul(r, r);
    if (neg(qsub(lo0.x, 0.0f)) || neg(qsub(lo0.y, 0.0f)) || neg(qsub(lo0.z, 0.0f))) return 0;
    const uint32_t tree = rw(hit);
    if (!positive(radius)) return 0;
    if (!(neg(qsub(hi0.x, 1024.0f)) && neg(qsub(hi0.y, 1024.0f)) && neg(qsub(hi0.z, 1024.0f)))) return 0;
    const int32_t ilo[3] = {ftoi0(lo0.x), ftoi0(lo0.y), ftoi0(lo0.z)}, ihi[3] = {ftoi0(hi0.x), ftoi0(hi0.y), ftoi0(hi0.z)};
    const L3 lo = muls(lo0, 1024.0f), hi = muls(hi0, 1024.0f);
    float r2 = qmul(rsq, kShrink);
    uint32_t obj = 0, found = 0, w2 = 0;  // (w2: vf2.w as the original leaves it, stored with the pushed-out position)
    Contact& regs = contact_registers();
    Contact c = regs;
    TriList out(flags);
    Verts verts{};
    ChunkBufs bufs{};
    Joints joints;
    joints.bufs = &bufs;
    uint32_t& a3 = joints.a3;

    const auto triangles = [&](uint32_t tri, uint32_t tend, auto&& word, const L3& rel, const L3& org, uint32_t owner) {
        for (; tri != tend && !out.full; tri += 4) {
            const uint32_t tw = word(tri), tf = tw >> 24;
            const Verts::Vert &k0 = verts[tw & 0xff], &k1 = verts[(tw >> 8) & 0xff], &k2 = verts[(tw >> 16) & 0xff];
            a3 = k1.oc;
            if ((k0.oc & a3 & k2.oc) != 0) continue;
            w2 = a3;
            if ((flags & kSkipFlags & tf) != 0) continue;
            a3 = ((flags >> 8) ^ tf) & kTypeMask;
            if ((flags & 0x20) != 0 && a3 == 0) continue;
            const L3 v1 = k0.p, e2 = sub3(k1.p, v1), e3 = sub3(k2.p, v1), from = sub3(rel, v1);
            const L3 n = opm(e3, e2);
            const float dn = hsum(mul3(from, n)), q = qdiv(dn, hsum(mul3(n, n)));
            a3 = 0;
            if ((flags & kBothSides) == 0 && neg(dn)) continue;
            // the plane's nearest point, then the triangle's
            L3 rp = madds(add3(kZero, from), sub3(kZero, n), q);
            const L3 off = muls(n, q);
            float d2 = hsum(mul3(off, off));
            if (neg(qsub(r2, d2))) continue;
            const L3 m7 = mul3(opm(rp, e2), n);
            a3 = bits(m7.x);
            const float s7 = hsum_y(m7), s8 = hsum_y(mul3(opm(e3, rp), n)), s9 = hsum_y(mul3(opm(sub3(rp, e2), sub3(e3, e2)), n));
            if (neg(s7) || neg(s8) || neg(s9)) {
                rp = edge_point(rp, e2, e3, s7, s8);
                const L3 e = sub3(rp, from);
                d2 = hsum(mul3(e, e));
                if (neg(qsub(r2, d2))) continue;
            }
            obj = owner;
            found = tf + 0x1000;
            const L3 wv1 = add3(v1, org);
            c.normal = add3(n, kZero);
            c.a = add3(kZero, wv1);
            c.b = add3(e2, wv1);
            c.c = add3(e3, wv1);
            if (out.on) {
                r2 = rsq;
                out.triangle(c, found, owner);
                continue;
            }
            r2 = qmul(d2, kShrink);
            c.point = add3(rp, wv1);
        }
    };
    if ((flags & 1) == 0) {
        const auto quarter = [](int32_t v) { return static_cast<int32_t>(static_cast<uint32_t>(v) >> 2); };
        const int32_t c0[3] = {quarter(ilo[0]), quarter(ilo[1]), quarter(ilo[2])}, c1[3] = {quarter(ihi[0]), quarter(ihi[1]), quarter(ihi[2])};
        tree_chunks<G>(tree, p, qsub(0.0f, rsq), c0, c1, false, bufs, [&](const L3& org, uint32_t b) {
            if (bufs.byte(b, 2) == 0 || out.full) return;
            const L3 rel = sub3(p, org), rlo = sub3(lo, org), rhi = sub3(hi, org);
            const int16_t blo[3] = {s16(ftoi0(rlo.x)), s16(ftoi0(rlo.y)), s16(ftoi0(rlo.z))}, bhi[3] = {s16(ftoi0(rhi.x)), s16(ftoi0(rhi.y)), s16(ftoi0(rhi.z))};
            const uint32_t nv = chunk_vertices(bufs, b, blo, bhi, verts);
            w2 = 0;
            const auto word = [&bufs, b](uint32_t at) { return bufs.word(b, at); };
            const uint32_t t0 = 4 + nv * 4, tend = t0 + bufs.byte(b, 0) * 4, quads = bufs.byte(b, 3);
            triangles(t0, tend, word, rel, org, tree);
            if (quads == 0 || out.full) return;
            chunk_quads(bufs, b, t0, tend, quads);
            triangles(t0, t0 + quads * 4, word, rel, org, tree);
        });
    }
    obj = 0;
    a3 = G::at(G::kGrid);
    int32_t early = -1;  // (the query's answer when it ends inside a moby)
    const auto sixteenth = [](float v) { return static_cast<uint32_t>(ftoi0(v)) >> 14; };
    const bool whole = !out.full && each_moby(sixteenth(lo.x), sixteenth(lo.y), sixteenth(hi.x), sixteenth(hi.y), ignore, [&](uint32_t m, uint32_t cursor) {
        const uint32_t col = rw(m + G::kCollision);
        if (query_stamp(m) == query || col == 0) return true;
        const L3 d0 = sub3(rl3(m), p), d = mul3(d0, d0);
        const float sr = qadd(r, rf(m + 0xc));
        if (positive(qmadd(qmadd(qsub(d.x, qmul(sr, sr)), 1.0f, d.y), 1.0f, d.z))) return true;
        const uint32_t count = kJointMatrices ? 1 : rh(col + ((flags & 4) == 0 ? 2u : 0u));
        const uint32_t vbytes = rw(col + 0xc);
        set_query_stamp(m, query);
        if (count != 0) {
            if (((flags & 2) == 0 ? 1u : 0u) == vbytes) return true;
            joints.pose(m, count, cursor);
        }
        const Place pl(m);
        if (vbytes != 0 && !triangles_off(m)) {
            if (kGame == 4 && (flags & 0x2000) != 0) return true;
            const L3 rel = sub3(p, pl.at);
            const uint32_t base = col + rw(col + 4) + 0x10, t0 = base + vbytes;
            moby_vertices(base, vbytes, pl, L3{qsub(rel.x, r), qsub(rel.y, r), qsub(rel.z, r)}, L3{qadd(rel.x, r), qadd(rel.y, r), qadd(rel.z, r)}, verts, &a3);
            w2 = static_cast<uint32_t>(rsh(base + ((vbytes + 0xf) & ~0xfu) + 0xe));  // (the vertex the loop fetched ahead)
            triangles(t0, t0 + rw(col + 8), tri_word_ee, rel, pl.at, m);
            if (out.full) return false;
        }
        if ((flags & 2) != 0 || rw(col + 4) == 0) return true;
        return each_primitive(Query::Sphere, joints, m, col, flags, [&](uint32_t rc, int32_t type) {
            const float sc = pl.scale;
            L3 pc, a{}, b{};
            float pw;
            const auto along = [&](const L3& ab) {
                const float t = clamp01(qadd(0.0f, qdiv(hsum(mul3(sub3(p, a), ab)), hsum(mul3(ab, ab)))));
                b = add3(a, ab);
                pc = add3(a, muls(ab, t));
            };
            if (type == 1) {
                pc = pl.world(muls(rl3(rc + 0x10), sc));
                pw = qmul(rf(rc + 0x1c), sc);
            } else if (type == 2) {
                w2 = rw(rc + 0xc);
                pc = pl.world(muls(add3(joints.position(static_cast<int32_t>(rw(rc + 4))), rl3(rc + 0x10)), sc));
                pw = qmul(rf(rc + 0xc), sc);
            } else if (type == 3) {
                w2 = rw(rc + 0xc);
                pw = qmul(rf(rc + 0x1c), sc);
                const float h = qmul(rf(rc + 4), sc);
                a = pl.world(muls(rl3(rc + 0x10), sc));
                if constexpr (kGame == 1) {  // upright
                    pc = a;
                    pc.z = vmin(qadd(a.z, h), vmax(a.z, p.z));
                } else {
                    along(muls(pl.r2, h));
                }
            } else {
                w2 = joints.word(joints.address(rsh(rc + 6)) + 0xc);
                a = pl.world(muls(joints.position(rsh(rc + 4)), sc));
                pw = qmul(rf(rc + 0xc), sc);
                along(sub3(pl.world(muls(joints.position(rsh(rc + 6)), sc)), a));
            }
            float psr = qadd(r, pw);
            psr = qmul(psr, psr);
            const L3 dv = sub3(pc, p);
            const float d2 = hsum(mul3(dv, dv));
            if (neg(qsub(psr, d2))) return true;
            float dist = qadd(0.0f, qsqrt(d2));
            const float inv = qadd(0.0f, qdiv(1.0f, dist));
            const float reach = vmin(qmul(dist, 1.0f), pw);
            const L3 push = muls(muls(sub3(p, pc), inv), reach), at = add3(pc, push), e = sub3(at, p);
            const float d2b = hsum(mul3(e, e));
            if (neg(qsub(r2, d2b))) return true;
            if (kGame >= 3 && out.on) {
                found = rc;
                out.primitive(type, pc, pw, a, b, m);
                return !out.full;
            }
            obj = m;
            found = 0u - rc;
            r2 = qmul(d2b, 1.0f);
            if (kGame >= 3 && static_cast<int32_t>(bits(d2b)) < 0x3e000000) {
                early = from_inside(p, pc, pw, r, m, found);
                return false;
            }
            c.point = add3(kZero, at);
            c.normal = add3(kZero, push);
            return true;
        });
    });
    if (!whole) {
        regs = c;
        return out.full ? 0 : early;
    }
    if (found == 0) return 0;
    const L3 away = sub3(p, c.point);
    c.point = muls(c.point, kFrom1024);
    if (out.on) {
        regs = c;
        return out.count();
    }
    c.a = muls(c.a, kFrom1024);
    c.b = muls(c.b, kFrom1024);
    c.c = muls(c.c, kFrom1024);
    regs = c;
    L3 push = muls(muls(away, qrsqrt(r, r2)), kFrom1024);
    // (Deadlocked: no push when the centre is on the contact; its code compares with the hit block's address, a tiny float)
    if (kGame == 4 && static_cast<int32_t>(bits(r2) - hit) < 0) push = kZero;
    finish(c, obj, found, add3(push, c.point), flt(w2));
    return 1;
}

// ---- the upright capsule ----
// The sphere's query with the axis's nearest point in the place of the centre.
template <class G>
int32_t Collide<G>::capsule(const float pos[3], float radius, float height, uint32_t flags, uint32_t ignore) {
    using namespace detail;
    flags = query_flags(flags);
    const uint32_t hit = G::at(G::kHit);
    const int32_t q0 = static_cast<int32_t>(rw(hit + 0x10));
    if (q0 < 0) return 0;
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    const L3 p0{pos[0], pos[1], pos[2]};
    L3 hi0{qadd(p0.x, radius), qadd(p0.y, radius), qadd(p0.z, radius)};
    const L3 lo0{qsub(p0.x, radius), qsub(p0.y, radius), qsub(p0.z, radius)};
    hi0.z = qadd(hi0.z, height);
    ww(hit + 0x10, query);
    G::on_query(Query::Capsule);
    const L3 p = muls(p0, 1024.0f);
    const float r = qmul(radius, 1024.0f), h = qmul(height, 1024.0f), rsq = qmul(r, r);
    if (neg(qsub(lo0.x, 0.0f)) || neg(qsub(lo0.y, 0.0f)) || neg(qsub(lo0.z, 0.0f))) return 0;
    const uint32_t tree = rw(hit);
    if (!positive(radius)) return 0;
    if (!(neg(qsub(hi0.x, 1024.0f)) && neg(qsub(hi0.y, 1024.0f)) && neg(qsub(hi0.z, 1024.0f)))) return 0;
    if (!positive(height)) return 0;
    const int32_t ilo[3] = {ftoi0(lo0.x), ftoi0(lo0.y), ftoi0(lo0.z)}, ihi[3] = {ftoi0(hi0.x), ftoi0(hi0.y), ftoi0(hi0.z)};
    const L3 lo = muls(lo0, 1024.0f), hi = muls(hi0, 1024.0f);
    float r2 = qmul(rsq, kShrink);
    uint32_t obj = 0, found = 0, w2 = 0;
    float v5y = 0.0f;  // (vf5.y, read by the mobys' bounding test when a height difference is exactly +0)
    Contact& regs = contact_registers();
    Contact c = regs;
    Verts verts{};
    ChunkBufs bufs{};
    Joints joints;
    joints.bufs = &bufs;
    uint32_t& a3 = joints.a3;

    const auto triangles = [&](uint32_t tri, uint32_t tend, auto&& word, const L3& rel, const L3& org, uint32_t owner) {
        for (; tri != tend; tri += 4) {
            const uint32_t tw = word(tri), tf = tw >> 24;
            const Verts::Vert &k0 = verts[tw & 0xff], &k1 = verts[(tw >> 8) & 0xff], &k2 = verts[(tw >> 16) & 0xff];
            a3 = k1.oc;
            if ((k0.oc & a3 & k2.oc) != 0) continue;
            w2 = a3;
            if ((flags & kSkipFlags & tf) != 0) continue;
            const L3 v1 = k0.p, e2 = sub3(k1.p, v1), e3 = sub3(k2.p, v1);
            const L3 bot = sub3(rel, v1);
            L3 top = bot;
            v5y = top.y;
            a3 = ((flags >> 8) ^ tf) & kTypeMask;
            top.z = qadd(top.z, h);
            if ((flags & 0x20) != 0 && a3 == 0) continue;
            const L3 n = opm(e3, e2);
            const float db = hsum(mul3(bot, n)), dt = hsum(mul3(top, n)), nn = hsum(mul3(n, n));
            if ((flags & kBothSides) == 0) {
                a3 = bits(dt);
                if (neg(flt(bits(db) & bits(dt)))) continue;
            }
            // `on`: the axis's point the triangle is measured from; q: n's scale from there to the plane
            const auto axis_at = [&](float z) { return L3{bot.x, bot.y, qadd(vmax(vmin(z, h), 0.0f), bot.z)}; };
            L3 on;
            float q;
            if (static_cast<int32_t>((bits(n.z) & 0x7fffffffu) - 0x3f800000u) < 0) {  // a wall: at its first corner's height
                on = axis_at(qsub(0.0f, bot.z));
                q = qdiv(hsum(mul3(on, n)), nn);
            } else {
                const float z2 = qsub(bot.z, e2.z), z3 = qsub(bot.z, e3.z), tz2 = qsub(top.z, e2.z), tz3 = qsub(top.z, e3.z);
                if (!neg(flt(bits(bot.z) | bits(z2) | bits(z3)))) {  // the axis is above it
                    on = bot;
                    q = qdiv(db, nn);
                } else if (neg(flt(bits(top.z) & bits(tz2) & bits(tz3)))) {  // below it
                    on = top;
                    q = qdiv(dt, nn);
                } else {  // the axis crosses the plane at x: the height of the triangle's point nearest to it
                    const L3 x{bot.x, bot.y, qsub(bot.z, qmul(h, qdiv(db, qmul(h, n.z))))};
                    v5y = x.y;
                    const float s7 = hsum_y(mul3(opm(x, e2), n)), s8 = hsum_y(mul3(opm(e3, x), n)), s9 = hsum_y(mul3(opm(sub3(x, e2), sub3(e3, e2)), n));
                    const float pz = !neg(s7) && !neg(s8) && !neg(s9) ? x.z : edge_point(x, e2, e3, s7, s8).z;
                    on = axis_at(qsub(pz, bot.z));
                    q = qdiv(hsum(mul3(on, n)), nn);
                }
            }
            const L3 off = muls(n, q);
            L3 rp = sub3(on, off);
            float d2 = hsum(mul3(off, off));
            a3 = 0;
            if (neg(qsub(r2, d2))) continue;
            const L3 m7 = mul3(opm(rp, e2), n);
            a3 = bits(m7.x);
            const float s7 = hsum_y(m7), s8 = hsum_y(mul3(opm(e3, rp), n)), s9 = hsum_y(mul3(opm(sub3(rp, e2), sub3(e3, e2)), n));
            if (neg(s7) || neg(s8) || neg(s9)) {
                rp = edge_point(rp, e2, e3, s7, s8);
                const L3 e = sub3(rp, on);
                d2 = hsum(mul3(e, e));
                if (neg(qsub(r2, d2))) continue;
            }
            obj = owner;
            found = tf + 0x1000;
            r2 = qmul(d2, kShrink);
            const L3 wv1 = add3(v1, org);
            c = Contact{add3(rp, wv1), add3(n, kZero), add3(kZero, wv1), add3(e2, wv1), add3(e3, wv1)};
        }
    };
    if ((flags & 1) == 0) {
        const auto quarter = [](int32_t v) { return static_cast<int32_t>(static_cast<uint32_t>(v) >> 2); };
        const int32_t c0[3] = {quarter(ilo[0]), quarter(ilo[1]), quarter(ilo[2])}, c1[3] = {quarter(ihi[0]), quarter(ihi[1]), quarter(ihi[2])};
        tree_chunks<G>(tree, p, qsub(0.0f, rsq), c0, c1, kGame >= 3, bufs, [&](const L3& org, uint32_t b) {
            if (bufs.byte(b, 2) == 0) return;
            const L3 rel = sub3(p, org), rlo = sub3(lo, org), rhi = sub3(hi, org);
            const int16_t blo[3] = {s16(ftoi0(rlo.x)), s16(ftoi0(rlo.y)), s16(ftoi0(rlo.z))}, bhi[3] = {s16(ftoi0(rhi.x)), s16(ftoi0(rhi.y)), s16(ftoi0(rhi.z))};
            const uint32_t nv = chunk_vertices(bufs, b, blo, bhi, verts);
            w2 = 0;
            const auto word = [&bufs, b](uint32_t at) { return bufs.word(b, at); };
            const uint32_t t0 = 4 + nv * 4, tend = t0 + bufs.byte(b, 0) * 4, quads = bufs.byte(b, 3);
            triangles(t0, tend, word, rel, org, tree);
            if (quads == 0) return;
            chunk_quads(bufs, b, t0, tend, quads);
            triangles(t0, t0 + quads * 4, word, rel, org, tree);
        });
    }
    obj = 0;
    a3 = G::at(G::kGrid);
    int32_t early = -1;
    const auto sixteenth = [](float v) { return static_cast<uint32_t>(ftoi0(v)) >> 14; };
    const bool whole = each_moby(sixteenth(lo.x), sixteenth(lo.y), sixteenth(hi.x), sixteenth(hi.y), ignore, [&](uint32_t m, uint32_t cursor) {
        // the bounding sphere: its distance in xy, then the heights
        const uint32_t col = rw(m + G::kCollision);
        if (query_stamp(m) == query || col == 0) return true;
        const L3 cm = rl3(m);
        const float sr = qadd(r, rf(m + 0xc));
        const float below = qsub(qsub(qsub(cm.z, sr), p.z), h), above = qsub(qadd(cm.z, sr), p.z);
        const float dx = qsub(cm.x, p.x), dy = qsub(cm.y, p.y);
        if (positive(qmadd(qsub(qmul(dx, dx), qmul(sr, sr)), 1.0f, qmul(dy, dy)))) return true;
        if (static_cast<int64_t>((static_cast<uint64_t>(bits(above)) << 32) | bits(v5y)) <= 0 || !neg(below)) return true;
        const uint32_t count = kJointMatrices ? 1 : rh(col + ((flags & 4) == 0 ? 2u : 0u));
        const uint32_t vbytes = rw(col + 0xc);
        set_query_stamp(m, query);
        if (count != 0) {
            if (((flags & 2) == 0 ? 1u : 0u) == vbytes) return true;
            joints.pose(m, count, cursor);
        }
        const Place pl(m);
        if (vbytes != 0 && !triangles_off(m)) {
            if (kGame == 4 && (flags & 0x2000) != 0) return true;
            v5y = qmul(pl.r2.y, pl.scale);
            const L3 rel = sub3(p, pl.at);
            const uint32_t base = col + rw(col + 4) + 0x10, t0 = base + vbytes;
            moby_vertices(base, vbytes, pl, L3{qsub(rel.x, r), qsub(rel.y, r), qsub(rel.z, r)}, L3{qadd(rel.x, r), qadd(rel.y, r), qadd(qadd(rel.z, r), h)}, verts, &a3);
            w2 = static_cast<uint32_t>(rsh(base + ((vbytes + 0xf) & ~0xfu) + 0xe));
            triangles(t0, t0 + rw(col + 8), tri_word_ee, rel, pl.at, m);
        }
        if ((flags & 2) != 0 || rw(col + 4) == 0) return true;
        return each_primitive(Query::Capsule, joints, m, col, flags, [&](uint32_t rc, int32_t type) {
            const float sc = pl.scale;
            L3 pc;
            float pw;
            // the nearest point of an axis (a, along ab) to the capsule's, in xy; of an upright one the part at its heights
            const auto along = [&](const L3& a, const L3& ab) {
                const L3 ap = sub3(p, a);
                const float num = qadd(qmul(ap.x, ab.x), qmul(ap.y, ab.y)), den = qadd(qmul(ab.x, ab.x), qmul(ab.y, ab.y));
                a3 = 0;
                if (!neg(qsub(1.0f, flt(bits(den) & 0x7fffffffu)))) {
                    pc = a;
                    pc.z = vmin(qadd(ab.z, a.z), vmax(a.z, p.z));
                } else {
                    pc = madds(add3(kZero, a), ab, clamp01(qadd(0.0f, qdiv(num, den))));
                }
            };
            if (type == 1) {
                pc = pl.world(muls(rl3(rc + 0x10), sc));
                pw = qmul(rf(rc + 0x1c), sc);
            } else if (type == 2) {
                w2 = rw(rc + 0xc);
                pc = pl.world(muls(add3(joints.position(static_cast<int32_t>(rw(rc + 4))), rl3(rc + 0x10)), sc));
                pw = qmul(rf(rc + 0xc), sc);
            } else if (type == 3) {
                w2 = rw(rc + 0xc);
                pw = qmul(rf(rc + 0x1c), sc);
                const L3 a = pl.world(muls(rl3(rc + 0x10), sc));
                const float tall = qmul(rf(rc + 4), sc);
                if constexpr (kGame == 1) {
                    pc = a;
                    pc.z = vmin(qadd(a.z, tall), vmax(a.z, p.z));
                } else {
                    along(a, muls(pl.r2, tall));
                }
            } else {
                w2 = joints.word(joints.address(rsh(rc + 6)) + 0xc);
                const L3 a = pl.world(muls(joints.position(rsh(rc + 4)), sc));
                pw = qmul(rf(rc + 0xc), sc);
                along(a, sub3(pl.world(muls(joints.position(rsh(rc + 6)), sc)), a));
            }
            const L3 axis{p.x, p.y, qadd(p.z, vmax(vmin(qsub(pc.z, p.z), h), 0.0f))};
            float psr = qadd(r, pw);
            psr = qmul(psr, psr);
            const L3 dv = sub3(pc, axis);
            const float d2 = hsum(mul3(dv, dv));
            if (neg(qsub(psr, d2))) return true;
            float dist = qadd(0.0f, qsqrt(d2));
            const float inv = qadd(0.0f, qdiv(1.0f, dist));
            const float reach = vmin(qmul(dist, 1.0f), pw);
            const L3 push = muls(muls(sub3(axis, pc), inv), reach), at = add3(pc, push), e = sub3(at, axis);
            v5y = push.y;
            const float d2b = hsum(mul3(e, e));
            if (neg(qsub(r2, d2b))) return true;
            obj = m;
            found = 0u - rc;
            r2 = qmul(d2b, 1.0f);
            if (kGame == 4 && static_cast<int32_t>(bits(d2b)) < 0x3e000000) {
                early = from_inside(axis, pc, pw, r, m, found);
                return false;
            }
            c.point = add3(kZero, at);
            c.normal = add3(kZero, push);
            return true;
        });
    });
    if (!whole) {
        regs = c;
        return early;
    }
    if (found == 0) return 0;
    const float q = qrsqrt(r, r2);
    L3 push = sub3(p, c.point);
    const float up = vmax(vmin(sub3(c.point, p).z, h), 0.0f);  // the contact's height on the axis
    c.point = muls(c.point, kFrom1024);
    c.a = muls(c.a, kFrom1024);
    c.b = muls(c.b, kFrom1024);
    c.c = muls(c.c, kFrom1024);
    regs = c;
    push.z = qadd(push.z, up);
    push = muls(push, q);
    push.z = qsub(push.z, up);
    push = add3(muls(push, kFrom1024), c.point);
    if (kGame == 4 && static_cast<int32_t>(bits(r2)) < 0x3e000000) {  // (Deadlocked: the contact on the axis, pushed straight up or down)
        const float ru = qmul(r, kFrom1024), hu = qmul(h, kFrom1024);
        push = c.point;
        push.z = neg(c.normal.z) ? qsub(qsub(push.z, ru), hu) : qadd(push.z, ru);
    }
    finish(c, obj, found, push, flt(w2));
    return 1;
}

// ---- the mobys a sphere touches ----
// A moby once a query (its stamp), when its triangles or else its primitives reach the sphere. With `rec`, those flagged 0x4000 get a
// contact record.
template <class G>
int32_t Collide<G>::mobys_in_sphere(const float pos[3], float radius, uint32_t flags, uint32_t ignore, const uint32_t* rec) {
    using namespace detail;
    flags = query_flags(flags);
    const uint32_t hit = G::at(G::kHit);
    const int32_t q0 = static_cast<int32_t>(rw(hit + 0x10));
    if (q0 < 0) return 0;
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    ww(hit + 0x10, query);
    G::on_query(Query::MobysInSphere);
    const L3 p0{pos[0], pos[1], pos[2]};
    const L3 lo{qsub(p0.x, radius), qsub(p0.y, radius), qsub(p0.z, radius)}, hi{qadd(p0.x, radius), qadd(p0.y, radius), qadd(p0.z, radius)};
    if (neg(qsub(lo.x, 0.0f)) || neg(qsub(lo.y, 0.0f)) || neg(qsub(lo.z, 0.0f))) return 0;
    if (!positive(radius)) return 0;
    if (!(neg(qsub(hi.x, 1024.0f)) && neg(qsub(hi.y, 1024.0f)) && neg(qsub(hi.z, 1024.0f)))) return 0;
    const L3 p = muls(p0, 1024.0f);
    const float r = qmul(radius, 1024.0f), r2 = qmul(r, r);
    uint32_t count = 0;
    const uint32_t mobys = G::at(G::kMobyList);
    Verts verts{};
    Joints joints;  // (no level in this query: the scratchpad's own words before the first posing)
    uint32_t& a3 = joints.a3;
    a3 = G::at(G::kGrid);
    const auto sixteenth = [](float v) { return static_cast<uint32_t>(ftoi0(v)) >> 4; };
    each_moby(sixteenth(lo.x), sixteenth(lo.y), sixteenth(hi.x), sixteenth(hi.y), ignore, [&](uint32_t m, uint32_t cursor) {
        const uint32_t col = rw(m + G::kCollision);
        if (query_stamp(m) == query || col == 0) return true;
        const L3 d0 = sub3(rl3(m), p), d = mul3(d0, d0);
        const float sr = qadd(r, rf(m + 0xc));
        if (positive(qmadd(qmadd(qsub(d.x, qmul(sr, sr)), 1.0f, d.y), 1.0f, d.z))) return true;
        set_query_stamp(m, query);
        joints.pose(m, kJointMatrices ? 1 : rh(col + ((flags & 4) == 0 ? 2u : 0u)), cursor);
        const Place pl(m);
        const auto triangle_hit = [&](uint32_t t) {
            const Verts::Vert &k0 = verts[rb(t)], &k1 = verts[rb(t + 1)], &k2 = verts[rb(t + 2)];
            const uint32_t tf = rb(t + 3);
            a3 = k1.oc;
            if ((k0.oc & a3 & k2.oc) != 0 || (flags & kSkipFlags & tf) != 0) return false;
            a3 = ((flags >> 8) ^ tf) & kTypeMask;
            if ((flags & 0x20) != 0 && a3 == 0) return false;
            const L3 v1 = k0.p, e2 = sub3(k1.p, v1), e3 = sub3(k2.p, v1), from = sub3(sub3(p, pl.at), v1);
            const L3 n = opm(e3, e2);
            const float dn = hsum(mul3(from, n)), q = qdiv(dn, hsum(mul3(n, n)));
            a3 = 0;
            if ((flags & kBothSides) == 0 && neg(dn)) return false;
            const L3 rp = madds(add3(kZero, from), sub3(kZero, n), q), off = muls(n, q);
            if (neg(qsub(r2, hsum(mul3(off, off))))) return false;
            const L3 m7 = mul3(opm(rp, e2), n);
            a3 = bits(m7.x);
            const float s7 = hsum_y(m7), s8 = hsum_y(mul3(opm(e3, rp), n)), s9 = hsum_y(mul3(opm(sub3(rp, e2), sub3(e3, e2)), n));
            if (!neg(s7) && !neg(s8) && !neg(s9)) return true;
            const L3 e = sub3(edge_point(rp, e2, e3, s7, s8), from);
            return !neg(qsub(r2, hsum(mul3(e, e))));
        };
        const auto primitive_hit = [&](uint32_t rc, int32_t type) {
            const float sc = pl.scale;
            L3 c;
            float w;
            const auto along = [&](const L3& a, const L3& ab) {
                const float t = clamp01(qadd(0.0f, qdiv(hsum(mul3(sub3(p, a), ab)), hsum(mul3(ab, ab)))));
                c = add3(a, muls(ab, t));
            };
            if (type == 1) {
                c = pl.world(muls(rl3(rc + 0x10), sc));
                w = qmul(rf(rc + 0x1c), sc);
            } else if (type == 2) {
                c = pl.world(muls(add3(joints.position(static_cast<int32_t>(rw(rc + 4))), rl3(rc + 0x10)), sc));
                w = qmul(rf(rc + 0xc), sc);
            } else if (type == 3) {
                c = pl.world(muls(rl3(rc + 0x10), sc));
                w = qmul(rf(rc + 0x1c), sc);
                const float h = qmul(rf(rc + 4), sc);
                if constexpr (kGame == 1) c.z = vmin(qadd(c.z, h), vmax(c.z, p.z));
                else along(L3{c}, muls(pl.r2, h));
            } else {
                const L3 a = pl.world(muls(joints.position(rsh(rc + 4)), sc));
                along(a, sub3(pl.world(muls(joints.position(rsh(rc + 6)), sc)), a));
                w = qmul(rf(rc + 0xc), sc);
            }
            float sum = qadd(r, w);
            sum = qmul(sum, sum);
            const L3 dv = sub3(c, p);
            const float d2 = hsum(mul3(dv, dv));
            if (neg(qsub(sum, d2))) return false;
            const float dist = qadd(0.0f, qsqrt(d2)), inv = qadd(0.0f, qdiv(1.0f, dist)), reach = vmin(qmul(dist, 1.0f), w);
            const L3 e = sub3(add3(c, muls(muls(sub3(p, c), inv), reach)), p);
            return !neg(qsub(r2, hsum(mul3(e, e))));
        };
        bool touched = false;
        const uint32_t vbytes = rw(col + 0xc);
        if (vbytes != 0 && !triangles_off(m)) {
            const L3 rel = sub3(p, pl.at);
            const uint32_t base = col + rw(col + 4) + 0x10, t0 = base + vbytes, tend = t0 + rw(col + 8);
            moby_vertices(base, vbytes, pl, L3{qsub(rel.x, r), qsub(rel.y, r), qsub(rel.z, r)}, L3{qadd(rel.x, r), qadd(rel.y, r), qadd(rel.z, r)}, verts, &a3);
            for (uint32_t t = t0; t != tend && !touched; t += 4) touched = triangle_hit(t);
        }
        if (!touched && rw(col + 4) != 0) touched = !each_primitive(Query::MobysInSphere, joints, m, col, flags, [&](uint32_t rc, int32_t type) { return !primitive_hit(rc, type); });
        if (touched) G::list_put(mobys, count++, m);
        return true;
    }, G::extra_targets(Query::MobysInSphere, flags, rec != nullptr));
    G::list_put(mobys, count, 0);
    Hit h;
    h.moby = G::list_get(mobys, 0);
    h.flags = 0x3f;
    put(h.point, kZero, 1.0f);
    G::store_hit(G::at(G::kHit), h, kHitMoby | kHitFlags | kHitPoint);
    if (rec != nullptr) {
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t m = G::list_get(mobys, i);
            if ((rh(m + 0x34) & 0x4000) != 0 && !G::consume_contact(m, rec))
                leave_contact(m, kZero, 1.0f, rec, 0, kGame <= 2);
        }
    }
    return static_cast<int32_t>(count);
}

// ---- the hero's own mesh ----
// Chunks (u16 x, y, z, radius in 1/64; u8 triangles, u16 vertices, their pointer), their vertices and triangles, 1/64 units. The
// nearest contact to the hit block as the sphere's. RAC3 and Deadlocked choose the chunks on integers, RAC1 and RAC2 on floats;
// Deadlocked's contact has the flags 0x100c whatever the triangle's.
template <class G>
int32_t Collide<G>::sphere_mesh(const float pos[3], float radius, uint32_t list_end) {
    using namespace detail;
    const uint32_t list = rw(G::at(G::kHeroMeshPtr));
    if (list == 0) return 0;
    struct EeMesh {
        uint32_t list;
        uint32_t entry(uint32_t i) const { return list + 0x10 + i * 0x10; }
        int32_t count() const { return static_cast<int32_t>(rw(list)); }
        uint32_t centre(uint32_t i, uint32_t axis) const { return rh(entry(i) + axis * 2); }
        uint32_t radius(uint32_t i) const { return rh(entry(i) + 6); }
        uint32_t ntri(uint32_t i) const { return rb(entry(i) + 8); }
        uint32_t nv(uint32_t i) const { return rh(entry(i) + 0xa); }
        uint32_t vert(uint32_t i, uint32_t v, uint32_t axis) const {
            return rh(rw(entry(i) + 0xc) + v * 8 + axis * 2);
        }
        uint32_t tri(uint32_t i, uint32_t t, uint32_t lane) const {
            return rb(rw(entry(i) + 0xc) + nv(i) * 8 + t * 4 + lane);
        }
    };
    return sphere_mesh_from(EeMesh{list}, pos, radius, list_end);
}

template <class G>
template <class Mesh>
int32_t Collide<G>::sphere_mesh_from(const Mesh& mesh, const float pos[3], float radius, uint32_t list_end) {
    using namespace detail;
    const float r = qmul(radius, 64.0f), rsq = qmul(r, r);
    const L3 p = muls(L3{pos[0], pos[1], pos[2]}, 64.0f);
    const L3 lo3{qsub(p.x, r), qsub(p.y, r), qsub(p.z, r)}, hi3{qadd(p.x, r), qadd(p.y, r), qadd(p.z, r)};
    float r2 = rsq;
    constexpr uint32_t kCap = 0x1000 / 4;  // (the original's list wraps at 1024 chunks: the first n mod 1024 are tested)
    uint32_t chunks[kCap];
    uint32_t n_chunks = 0;
    const auto near = [&](uint32_t e) {
        if constexpr (kGame >= 3) {
            const int32_t size = static_cast<int32_t>(mesh.radius(e) - static_cast<uint32_t>(ftoi0(qmul(qmsub(0.0f, 1.0f, radius), 64.0f))));
            int32_t left = 0;
            const int32_t at[3] = {ftoi0(p.x), ftoi0(p.y), ftoi0(p.z)};
            const auto half2 = [](int32_t v) {
                const int32_t h = s16(v >> 1);
                return static_cast<uint32_t>(h * h);
            };
            uint32_t sum = half2(size);
            for (uint32_t i = 0; i < 3; ++i) {
                const uint32_t d = mesh.centre(e, i) - static_cast<uint32_t>(at[i]);
                const uint32_t far = static_cast<int32_t>(d) < 0 ? 0u - d : d;
                left |= static_cast<int32_t>(static_cast<uint32_t>(size) - far);
                sum -= half2(static_cast<int32_t>(d));
            }
            return left >= 0 && static_cast<int32_t>(sum) >= 0;
        } else {
            const L3 c{static_cast<float>(mesh.centre(e, 0)), static_cast<float>(mesh.centre(e, 1)), static_cast<float>(mesh.centre(e, 2))};
            const float s = qadd(r, static_cast<float>(mesh.radius(e)));
            const L3 d0 = sub3(c, p), d = mul3(d0, d0);
            const float y = qmadd(qmadd(qsub(d.y, qmul(s, s)), 1.0f, d.x), 1.0f, d.z);
            return static_cast<int64_t>((static_cast<uint64_t>(bits(y)) << 32) | bits(d.x)) <= 0;
        }
    };
    for (int32_t i = 0, count = mesh.count(); i < count; ++i) {
        const uint32_t e = static_cast<uint32_t>(i);
        if (!near(e)) continue;
        if (n_chunks < kCap) chunks[n_chunks] = e;
        ++n_chunks;
    }
    const uint16_t lo[3] = {static_cast<uint16_t>(ftoi0(lo3.x)), static_cast<uint16_t>(ftoi0(lo3.y)), static_cast<uint16_t>(ftoi0(lo3.z))};
    const uint16_t hi[3] = {static_cast<uint16_t>(ftoi0(hi3.x)), static_cast<uint16_t>(ftoi0(hi3.y)), static_cast<uint16_t>(ftoi0(hi3.z))};
    Verts verts{};
    Contact c = contact_registers();
    uint32_t found = 0, w2 = 0, to = list_end;
    for (uint32_t i = 0; i < (n_chunks & (kCap - 1)); ++i) {
        const uint32_t e = chunks[i];
        int32_t left = static_cast<int32_t>(mesh.nv(e));
        uint32_t vi = 0;
        do {
            for (uint32_t k = 0; k < 2; ++k, ++vi) {
                uint32_t oc = 0;
                uint16_t c3[3];
                for (uint32_t a = 0; a < 3; ++a) {
                    c3[a] = static_cast<uint16_t>(mesh.vert(e, vi, a));
                    if ((static_cast<uint16_t>(c3[a] - lo[a]) & 0x8000u) != 0) oc |= 1u << (a * 8);
                    if ((static_cast<uint16_t>(hi[a] - c3[a]) & 0x8000u) != 0) oc |= 2u << (a * 8);
                }
                verts.put(vi, L3{static_cast<float>(c3[0]), static_cast<float>(c3[1]), static_cast<float>(c3[2])}, oc);
                if (k == 1) w2 = mesh.vert(e, vi, 3);
            }
            left -= 2;
        } while (left > 0);
        for (uint32_t t = 0, end = mesh.ntri(e); t < end; ++t) {
            const Verts::Vert &k0 = verts[mesh.tri(e, t, 0)], &k1 = verts[mesh.tri(e, t, 1)], &k2 = verts[mesh.tri(e, t, 2)];
            if ((k0.oc & k1.oc & k2.oc) != 0) continue;
            w2 = k1.oc;
            const L3 v1 = k0.p, e2 = sub3(k1.p, v1), e3 = sub3(k2.p, v1), from = sub3(p, v1);
            const L3 n = opm(e3, e2);
            const float dn = hsum(mul3(from, n)), q = qdiv(dn, hsum(mul3(n, n)));
            if (neg(dn)) continue;
            L3 rp = madds(add3(kZero, from), sub3(kZero, n), q);
            const L3 off = muls(n, q);
            float d2 = hsum(mul3(off, off));
            if (neg(qsub(r2, d2))) continue;
            const float s7 = hsum_y(mul3(opm(rp, e2), n)), s8 = hsum_y(mul3(opm(e3, rp), n)), s9 = hsum_y(mul3(opm(sub3(rp, e2), sub3(e3, e2)), n));
            if (neg(s7) || neg(s8) || neg(s9)) {
                rp = edge_point(rp, e2, e3, s7, s8);
                const L3 d = sub3(rp, from);
                d2 = hsum(mul3(d, d));
                if (neg(qsub(r2, d2))) continue;
            }
            found = kGame == 4 ? 0x100cu : mesh.tri(e, t, 3) + 0x1000;
            r2 = qmul(d2, kShrink);
            c = Contact{add3(rp, v1), add3(n, kZero), add3(kZero, v1), add3(e2, v1), add3(e3, v1)};
            if (kGame >= 3 && list_end != 0 && to != list_end - 0x1000) {
                r2 = rsq;
                to -= 0x40;
                wq(to, muls(c.a, kFrom64), flt(found));
                wq(to + 0x10, muls(c.b, kFrom64), 0.0f);
                wq(to + 0x20, muls(c.c, kFrom64), 0.0f);
                wq(to + 0x30, c.normal, qmul(1.0f, hsum(mul3(c.normal, c.normal))));
            } else if (kGame >= 3 && list_end != 0) {
                r2 = rsq;
            }
        }
    }
    if (kGame >= 3 && list_end != 0) {
        contact_registers() = c;
        return static_cast<int32_t>((list_end - to) >> 6);
    }
    if (found == 0) return 0;
    const L3 push = muls(muls(sub3(p, c.point), qrsqrt(r, r2)), kFrom64);
    c.point = muls(c.point, kFrom64);
    c.a = muls(c.a, kFrom64);
    c.b = muls(c.b, kFrom64);
    c.c = muls(c.c, kFrom64);
    contact_registers() = c;
    finish(c, 0, found, add3(push, c.point), flt(w2));
    return 1;
}

}  // namespace RAC_PS2_NS::collision

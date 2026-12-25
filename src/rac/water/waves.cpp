// See waves.h and docs/water.md.
#include <rac/water/waves.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace rac::water {

namespace {
constexpr float kFlat = 2e-4f;  // a grid lower than this everywhere is flat (its slope is far under what an 8-bit picture shows)
constexpr float kSteep = 0.4f;  // the slope over which a crest foams (all it can at about twice that)
constexpr float kFoamIn = 0.08f;  // how much of its foam a crest makes in a tick: it grows over some ten of them
constexpr float kFar = 4.0f;    // a body that moved farther than this in a tick was put there
constexpr float kFarthest = 12.0f;  // (and in the ticks it was not seen)
constexpr float kPlunge = 0.2f;     // units a tick: a body falling in this fast makes twice the hollow it leaves

// Four numbers at a time, written out: the games compile the engine with -frounding-math and at -O2, where the compilers leave plain
// loops one number at a time (six times slower). The same operations in the same order: the same bits as the plain loop
using F4 = float __attribute__((vector_size(16)));
using I4 = int32_t __attribute__((vector_size(16)));
inline F4 load(const float* p) {
    F4 v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
inline void store(float* p, F4 v) { std::memcpy(p, &v, sizeof v); }
inline F4 all(float x) { return F4{x, x, x, x}; }
#if defined(__SSE2__)
inline F4 at_least(F4 v, F4 lo) { return _mm_max_ps(lo, v); }  // (lo > v ? lo : v)
inline F4 at_most(F4 v, F4 hi) { return _mm_min_ps(hi, v); }
inline bool any(I4 mask) { return _mm_movemask_ps(reinterpret_cast<F4>(mask)) != 0; }
#else
inline F4 pick(I4 mask, F4 a, F4 b) { return reinterpret_cast<F4>((mask & reinterpret_cast<I4>(a)) | (~mask & reinterpret_cast<I4>(b))); }
inline F4 at_least(F4 v, F4 lo) { return pick(v < lo, lo, v); }
inline F4 at_most(F4 v, F4 hi) { return pick(hi < v, hi, v); }
inline bool any(I4 mask) { return (mask[0] | mask[1] | mask[2] | mask[3]) != 0; }
#endif
inline I4 bits(F4 v) { return reinterpret_cast<I4>(v) & 0x7fffffff; }  // (the absolute value: such bits order as the numbers do)
inline I4 larger(I4 a, I4 b) {
    const I4 m = a > b;
    return (a & m) | (b & ~m);
}
inline float largest(I4 v) { return std::bit_cast<float>(std::max(std::max(v[0], v[1]), std::max(v[2], v[3]))); }
}  // namespace

// orig: (none)
Waves::Waves(const WaveParams& p) : p_(p), n_(std::max(p.size & ~3, 8)) {  // (whole fours)
    const size_t cells = static_cast<size_t>(n_) * static_cast<size_t>(n_);
    h_.assign(cells, 0.0f);
    prev_.assign(cells, 0.0f);
    tmp_.assign(cells, 0.0f);
    foam_.assign(cells, 0.0f);
    foam2_.assign(cells, 0.0f);
    for (Rows* on : {&h_on_, &prev_on_, &tmp_on_, &foam_on_, &foam2_on_}) on->assign(static_cast<size_t>(n_), 0);
    top_.assign(static_cast<size_t>(n_), 0.0f);
    fade_ = std::exp(-std::log(2.0f) * p_.tick / std::max(p_.foam_half_life, 0.01f));
    // (the nine-point scheme below is stable up to k = 3/4: held under it whatever a game asks for)
    const float c = p_.speed * p_.tick / p_.cell;
    k_ = std::clamp(c * c, 0.0f, 0.7f);
    // (a wave's height falls with half the rate its speed is damped by)
    const float open = std::exp(-2.0f * std::log(2.0f) * p_.tick / std::max(p_.half_life, 0.01f));
    const int b = std::clamp(p_.border, 1, n_ / 2 - 1);
    keep_.resize(static_cast<size_t>(n_));
    for (int i = 0; i < n_; ++i) {
        const float in = std::max(0.0f, static_cast<float>(b - std::min(i, n_ - 1 - i)) / static_cast<float>(b));
        keep_[static_cast<size_t>(i)] = open * (1.0f - 0.35f * in * in * in);  // (growing slowly: a sudden edge would send waves back)
    }
    ox_ = oy_ = -n_ / 2;
}

// orig: (none)
void Waves::reset() {
    const auto flat = [this](std::vector<float>& g, Rows& on) {
        for (int j = 0; j < n_; ++j)
            if (on[static_cast<size_t>(j)] != 0) std::fill_n(g.data() + static_cast<ptrdiff_t>(j) * n_, n_, 0.0f), on[static_cast<size_t>(j)] = 0;
    };
    flat(h_, h_on_);
    flat(prev_, prev_on_);
    flat(foam_, foam_on_);
    foamy_ = false;
    quiet_ = true;
}

// orig: (none) — a grid's content moved by -sx, -sy cells, in place; what comes in is flat
void Waves::scroll(std::vector<float>& g, Rows& on, int sx, int sy) {
    const int i0 = std::max(0, -sx), i1 = std::min(n_, n_ - sx);
    for (int k = 0; k < n_; ++k) {
        const int j = sy >= 0 ? k : n_ - 1 - k, from = j + sy;  // (away from what is still to be read)
        float* to = g.data() + static_cast<ptrdiff_t>(j) * n_;
        uint8_t& live = on[static_cast<size_t>(j)];
        if (from < 0 || from >= n_ || on[static_cast<size_t>(from)] == 0) {
            if (live != 0) std::fill_n(to, n_, 0.0f);
            live = 0;
            continue;
        }
        std::memmove(to + i0, g.data() + static_cast<ptrdiff_t>(from) * n_ + (i0 + sx), static_cast<size_t>(i1 - i0) * sizeof(float));
        std::fill(to, to + i0, 0.0f);
        std::fill(to + i1, to + n_, 0.0f);
        live = 1;
    }
}

// orig: (none)
void Waves::centre(float x, float y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    const int64_t nx = std::llround(x / p_.cell) - n_ / 2, ny = std::llround(y / p_.cell) - n_ / 2;
    const int64_t dx = nx - ox_, dy = ny - oy_;
    if (dx == 0 && dy == 0) return;
    ox_ = nx;
    oy_ = ny;
    if (quiet_) return;
    if (std::abs(dx) >= n_ || std::abs(dy) >= n_) return reset();
    const int sx = static_cast<int>(dx), sy = static_cast<int>(dy);
    scroll(h_, h_on_, sx, sy);
    scroll(prev_, prev_on_, sx, sy);
    if (!foamy_) return;
    scroll(foam_, foam_on_, sx, sy);
    // (its rim is never written by a tick: foam brought there would lie there for good, and the grid never rest)
    const size_t N = static_cast<size_t>(n_);
    for (size_t i = 0; i < N; ++i) foam_[i] = foam_[(N - 1) * N + i] = foam_[i * N] = foam_[i * N + N - 1] = 0.0f;
}

// orig: (none)
bool Waves::touches(float x, float y, float radius) const {
    const float side = static_cast<float>(n_ - 1) * p_.cell;
    return x + radius > x0() && y + radius > y0() && x - radius < x0() + side && y - radius < y0() + side;
}

// orig: (none)
void Waves::drop(float x, float y, float radius, float height) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(height) || height == 0.0f || !touches(x, y, radius)) return;
    const float r = std::max(radius, 1.5f * p_.cell) / p_.cell;  // (narrower than the grid holds: as narrow as it can)
    const float cx = (x - x0()) / p_.cell, cy = (y - y0()) / p_.cell;
    const int i0 = std::max(0, static_cast<int>(std::ceil(cx - r))), i1 = std::min(n_ - 1, static_cast<int>(std::floor(cx + r)));
    const int j0 = std::max(0, static_cast<int>(std::ceil(cy - r))), j1 = std::min(n_ - 1, static_cast<int>(std::floor(cy + r)));
    for (int j = j0; j <= j1; ++j) {
        h_on_[static_cast<size_t>(j)] = prev_on_[static_cast<size_t>(j)] = 1;
        for (int i = i0; i <= i1; ++i) {
            const float dx = (static_cast<float>(i) - cx) / r, dy = (static_cast<float>(j) - cy) / r, q = dx * dx + dy * dy;
            if (q >= 1.0f) continue;
            // (smooth at the rim; the integral over the circle of (1 - q)^2 (1 - 4 q) is 0: as much water goes down as comes up)
            const float v = height * (1.0f - q) * (1.0f - q) * (1.0f - 4.0f * q);
            const size_t at = static_cast<size_t>(j) * static_cast<size_t>(n_) + static_cast<size_t>(i);
            h_[at] += v;  // (both: moved, not pushed)
            prev_[at] += v;
        }
    }
    quiet_ = false;
}

// orig: (none) — the highest absolute height
float Waves::highest(const std::vector<float>& g, const Rows& on) const {
    I4 most{};
    for (int j = 0; j < n_; ++j) {
        if (on[static_cast<size_t>(j)] == 0) continue;
        const float* p = g.data() + static_cast<ptrdiff_t>(j) * n_;
        for (int i = 0; i < n_; i += 4) most = larger(most, bits(load(p + i)));
    }
    return largest(most);
}

// orig: (none) — h'' = speed^2 laplacian(h), less the damping: a row's next heights from these and the last ones, into tmp_; the highest
float Waves::wave_row(int j) {
    const int n = n_;
    const size_t J = static_cast<size_t>(j);
    float* o = tmp_.data() + static_cast<ptrdiff_t>(j) * n;
    if (j == 0 || j == n - 1 || (h_on_[J - 1] | h_on_[J] | h_on_[J + 1] | prev_on_[J]) == 0) {  // (the rim: held flat)
        if (tmp_on_[J] != 0) std::fill_n(o, n, 0.0f), tmp_on_[J] = 0;
        return 0.0f;
    }
    const float* m = h_.data() + static_cast<ptrdiff_t>(j) * n;
    const float *u = m - n, *d = m + n, *p = prev_.data() + static_cast<ptrdiff_t>(j) * n, *keep = keep_.data();
    const float side = k_ * (4.0f / 6.0f), diag = k_ * (1.0f / 6.0f);
    const F4 kj = all(keep[j]), sides = all(side), diags = all(diag), middle = all(4.0f * side + 4.0f * diag);
    const F4 top = all(p_.max_height), bottom = all(-p_.max_height), least = all(1e-9f);
    I4 most{};
    // (from the second number, so the last four begin at n - 3 and end past the row's end: they are made apart)
    const auto four = [&](int i) {
        const F4 c = load(m + i);
        const F4 s = load(m + i - 1) + load(m + i + 1) + load(u + i) + load(d + i);
        const F4 x = load(u + i - 1) + load(u + i + 1) + load(d + i - 1) + load(d + i + 1);
        // (nine points: a ring stays a ring, where the plain five make it a diamond)
        const F4 lap = sides * s + diags * x - middle * c;
        F4 v = c + (c - load(p + i)) * at_most(load(keep + i), kj) + lap;
        v = at_most(at_least(v, bottom), top);
        // (ahead of a ring's front: left to shrink, they become denormals, slow to work with)
        return reinterpret_cast<F4>(reinterpret_cast<I4>(v) & (reinterpret_cast<F4>(bits(v)) >= least));
    };
    for (int i = 1; i + 4 < n; i += 4) {
        const F4 v = four(i);
        store(o + i, v);
        most = larger(most, bits(v));
    }
    const F4 v = four(n - 5);  // (some made twice, the same)
    store(o + n - 5, v);
    o[0] = o[n - 1] = 0.0f;
    const float high = largest(larger(most, bits(v)));
    tmp_on_[J] = high > 0.0f;
    return high;
}

// orig: (none) — a row's foam from the new heights (tmp_), into foam2_: more on the crests that are
// steep, all of it fading and spreading a little. Whether there is any
bool Waves::foam_row(int j) {
    const int n = n_;
    const size_t J = static_cast<size_t>(j);
    float* o = foam2_.data() + static_cast<ptrdiff_t>(j) * n;
    // (lower than this no slope reaches kSteep)
    const bool steep_near = std::max({top_[J - 1], top_[J], top_[J + 1]}) > 0.5f * kSteep * p_.cell;
    if (!steep_near && (foam_on_[J - 1] | foam_on_[J] | foam_on_[J + 1]) == 0) {
        if (foam2_on_[J] != 0) std::fill_n(o, n, 0.0f), foam2_on_[J] = 0;
        return false;
    }
    const float* m = tmp_.data() + static_cast<ptrdiff_t>(j) * n;
    const float* f = foam_.data() + static_cast<ptrdiff_t>(j) * n;
    const F4 fade = all(fade_), per = all(0.5f / p_.cell), low = all(kSteep * kSteep), over = all(1.0f / (3.0f * kSteep * kSteep));
    const F4 none = all(0.0f), one = all(1.0f), stays = all(0.96f), spreads = all(0.01f), rises = all(12.0f), in = all(kFoamIn), least = all(1e-3f);
    I4 most{};
    const auto four = [&](int i) {
        const F4 sx = (load(m + i + 1) - load(m + i - 1)) * per, sy = (load(m + i + n) - load(m + i - n)) * per;
        const F4 steep = at_most(at_least((sx * sx + sy * sy - low) * over, none), one);
        const F4 crest = at_most(at_least(load(m + i) * rises, none), one);
        const F4 old = (stays * load(f + i) + spreads * (load(f + i - 1) + load(f + i + 1) + load(f + i - n) + load(f + i + n))) * fade;
        const F4 v = old + (one - old) * steep * crest * in;
        return reinterpret_cast<F4>(reinterpret_cast<I4>(v) & (v >= least));
    };
    for (int i = 1; i + 4 < n; i += 4) {
        const F4 v = four(i);
        store(o + i, v);
        most = larger(most, bits(v));
    }
    const F4 v = four(n - 5);
    store(o + n - 5, v);
    const bool some = largest(larger(most, bits(v))) > 0.0f;
    foam2_on_[J] = some ? 1 : 0;
    return some;
}

// orig: (none)
void Waves::step() {
    if (quiet_) return;
    const int n = n_;
    float high = 0.0f;
    bool foamy = false;
    // (the foam a row behind the heights: it looks at the rows on both sides, still at hand)
    for (int j = 0; j < n; ++j) {
        high = std::max(high, top_[static_cast<size_t>(j)] = wave_row(j));
        if (j >= 2) foamy |= foam_row(j - 1);
    }
    prev_.swap(h_), prev_on_.swap(h_on_);
    h_.swap(tmp_), h_on_.swap(tmp_on_);
    foam_.swap(foam2_), foam_on_.swap(foam2_on_);  // (the rim of both is never written: 0)
    foamy_ = foamy;
    // (two ticks in a row: water passing through flat on its way up is not at rest)
    if (!foamy_ && high < kFlat && highest(prev_, prev_on_) < kFlat) reset();
}

// orig: (none)
void Waves::texels(std::vector<float>& out) const {
    const size_t n = static_cast<size_t>(n_);
    out.resize(2 * n * n);
    for (size_t j = 0; j < n; ++j) {
        const float *h = h_.data() + j * n, *f = foam_.data() + j * n;
        float* o = out.data() + 2 * j * n;
        if ((h_on_[j] | foam_on_[j]) == 0) {
            std::fill_n(o, 2 * n, 0.0f);
            continue;
        }
#if defined(__has_builtin) && __has_builtin(__builtin_shufflevector)
        for (size_t i = 0; i < n; i += 4) {
            const F4 a = load(h + i), b = load(f + i);
            store(o + 2 * i, __builtin_shufflevector(a, b, 0, 4, 1, 5));
            store(o + 2 * i + 4, __builtin_shufflevector(a, b, 2, 6, 3, 7));
        }
#else
        for (size_t i = 0; i < n; ++i) o[2 * i] = h[i], o[2 * i + 1] = f[i];
#endif
    }
}

// orig: (none)
std::array<float, 4> Waves::box(float strength) const {
    return {x0(), y0(), 1.0f / p_.cell, quiet_ ? 0.0f : strength};
}

// orig: (none)
float Waves::at(float x, float y) const {
    const float fx = (x - x0()) / p_.cell, fy = (y - y0()) / p_.cell;
    const int i = static_cast<int>(std::floor(fx)), j = static_cast<int>(std::floor(fy));
    if (i < 0 || j < 0 || i >= n_ - 1 || j >= n_ - 1) return 0.0f;
    const float u = fx - static_cast<float>(i), v = fy - static_cast<float>(j);
    const float* a = h_.data() + static_cast<ptrdiff_t>(j) * n_ + i;
    return (a[0] * (1 - u) + a[1] * u) * (1 - v) + (a[n_] * (1 - u) + a[n_ + 1] * u) * v;
}

// orig: (none)
void Surface::triangle(const float* a, const float* b, const float* c) {
    Tri t;
    t.u[0] = b[0] - a[0], t.u[1] = b[1] - a[1], t.du = b[2] - a[2];
    t.v[0] = c[0] - a[0], t.v[1] = c[1] - a[1], t.dv = c[2] - a[2];
    const float area = t.u[0] * t.v[1] - t.u[1] * t.v[0];
    const float nx = t.u[1] * t.dv - t.du * t.v[1], ny = t.du * t.v[0] - t.u[0] * t.dv;
    if (!(std::fabs(area) > 1e-6f) || nx * nx + ny * ny > area * area) return;  // (steeper than 45 degrees: a waterfall)
    t.inv = 1.0f / area;
    const size_t lane = tris_.size() % 4;
    if (lane == 0) {  // (a new four: the places not taken yet hold boxes nothing is in)
        Boxes& e = boxes_.emplace_back();
        std::fill_n(e.x0, 4, 1.0f), std::fill_n(e.y0, 4, 1.0f), std::fill_n(e.x1, 4, -1.0f), std::fill_n(e.y1, 4, -1.0f);
    }
    Boxes& e = boxes_.back();
    e.x0[lane] = std::min({a[0], b[0], c[0]}), e.x1[lane] = std::max({a[0], b[0], c[0]});
    e.y0[lane] = std::min({a[1], b[1], c[1]}), e.y1[lane] = std::max({a[1], b[1], c[1]});
    for (int k = 0; k < 3; ++k) t.a[k] = a[k];
    tris_.push_back(t);
}

// orig: (none)
bool Surface::level(float x, float y, float z, float reach, float* out) const {
    bool found = false;
    const F4 X = all(x), Y = all(y);
    for (size_t b = 0; b < boxes_.size(); ++b) {
        const Boxes& e = boxes_[b];
        const I4 in = (X >= load(e.x0)) & (Y >= load(e.y0)) & (X <= load(e.x1)) & (Y <= load(e.y1));
        if (!any(in)) continue;
        for (int lane = 0; lane < 4; ++lane) {
            if (in[lane] == 0) continue;
            const Tri& t = tris_[4 * b + static_cast<size_t>(lane)];
            const float px = x - t.a[0], py = y - t.a[1];
            const float u = (px * t.v[1] - py * t.v[0]) * t.inv, v = (t.u[0] * py - t.u[1] * px) * t.inv;
            if (u < -1e-4f || v < -1e-4f || u + v > 1.0002f) continue;
            const float h = t.a[2] + u * t.du + v * t.dv;
            if (std::fabs(h - z) <= reach) reach = std::fabs(h - z), *out = h, found = true;
        }
    }
    return found;
}

// orig: (none)
float cut_radius(const Body& b, float level) {
    const float d = level < b.z0 ? b.z0 - level : level > b.z1 ? level - b.z1 : 0.0f;
    return d < b.radius ? std::sqrt(b.radius * b.radius - d * d) : 0.0f;
}

// orig: (none)
void Bodies::put(Waves* w, uint64_t key, const Body& b, float cut, float over) {
    const auto [it, fresh] = seen_.try_emplace(key);
    Seen& s = it->second;
    const Seen now{b.x, b.y, b.z0, cut, depth_ * cut, over, tick_};
    if (!fresh && w != nullptr) {
        const float dx = now.x - s.x, dy = now.y - s.y, dz = now.z - s.z;
        const float moved = dx * dx + dy * dy + dz * dz;
        const float ticks = static_cast<float>(std::max(tick_ - s.tick, 1u)), far_ = std::min(kFar * ticks, kFarthest);
        if (moved > 0.0f && moved < far_ * far_) {
            w->drop(s.x, s.y, 2.0f * s.cut, s.depth);  // (twice the cut: the kernel's hollow is its inner half)
            w->drop(now.x, now.y, 2.0f * now.cut, -now.depth);
            // (coming down from the air it hits the water: a splash besides, the faster the higher)
            if (s.cut == 0.0f && now.cut > 0.0f && s.over > 0.0f && dz < 0.0f)
                w->drop(now.x, now.y, 2.0f * b.radius, -depth_ * b.radius * std::min(-dz / (ticks * kPlunge), 2.0f));
            if (s.cut == 0.0f && now.cut == 0.0f && s.over * now.over < 0.0f) {
                const float k = s.over / (s.over - now.over);
                w->drop(s.x + dx * k, s.y + dy * k, 2.0f * b.radius, -depth_ * b.radius);
            }
        }
    }
    s = now;
}

// orig: (none)
void Bodies::move(Waves& w, uint64_t key, const Body& b, float level) { put(&w, key, b, cut_radius(b, level), 0.5f * (b.z0 + b.z1) - level); }

// orig: (none)
void Bodies::dry(uint64_t key, const Body& b) { put(nullptr, key, b, 0.0f, 0.0f); }

// orig: (none)
void Bodies::end() {
    std::erase_if(seen_, [this](const auto& e) { return tick_ - e.second.tick > kAway; });
}

}  // namespace rac::water

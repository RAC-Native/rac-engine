// See waves.h and docs/water.md.
#include <rac/water/waves.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace rac::water {

namespace {
constexpr float kFlat = 2e-4f;  // a grid lower than this everywhere is flat (its slope is far under what an 8-bit picture shows)
constexpr float kSteep = 0.4f;  // the slope over which a crest foams (all it can at about twice that)
constexpr float kFoamIn = 0.08f;  // how much of its foam a crest makes in a tick: it grows over some ten of them
constexpr float kFar = 4.0f;    // a body that moved farther than this in a tick was put there
constexpr float kFarthest = 12.0f;  // (and in the ticks it was not seen)
constexpr float kPlunge = 0.2f;     // units a tick: a body falling in this fast makes twice the hollow it leaves
// orig: (none) — the highest absolute height (as the floats' own bits, which order as they do: the compiler makes it wide)
float highest(const std::vector<float>& g) {
    int32_t most = 0;
    for (float v : g) most = std::max(most, std::bit_cast<int32_t>(v) & 0x7fffffff);
    return std::bit_cast<float>(most);
}
}  // namespace

// orig: (none)
Waves::Waves(const WaveParams& p) : p_(p), n_(std::max(p.size, 8)) {
    const size_t cells = static_cast<size_t>(n_) * static_cast<size_t>(n_);
    h_.assign(cells, 0.0f);
    prev_.assign(cells, 0.0f);
    tmp_.assign(cells, 0.0f);
    foam_.assign(cells, 0.0f);
    foam2_.assign(cells, 0.0f);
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
    std::fill(h_.begin(), h_.end(), 0.0f);
    std::fill(prev_.begin(), prev_.end(), 0.0f);
    if (foamy_) std::fill(foam_.begin(), foam_.end(), 0.0f);
    foamy_ = false;
    quiet_ = true;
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
    for (std::vector<float>* g : {&h_, &prev_, &foam_}) {
        if (g == &foam_ && !foamy_) continue;
        std::fill(tmp_.begin(), tmp_.end(), 0.0f);
        const int i0 = std::max(0, -sx), i1 = std::min(n_, n_ - sx);
        for (int j = std::max(0, -sy); j < std::min(n_, n_ - sy); ++j) {
            const float* from = g->data() + static_cast<ptrdiff_t>(j + sy) * n_ + (i0 + sx);
            std::copy(from, from + (i1 - i0), tmp_.data() + static_cast<ptrdiff_t>(j) * n_ + i0);
        }
        g->swap(tmp_);
    }
}

// orig: (none)
bool Waves::near(float x, float y, float radius) const {
    const float side = static_cast<float>(n_ - 1) * p_.cell;
    return x + radius > x0() && y + radius > y0() && x - radius < x0() + side && y - radius < y0() + side;
}

// orig: (none)
void Waves::drop(float x, float y, float radius, float height) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(height) || height == 0.0f || !near(x, y, radius)) return;
    const float r = std::max(radius, 1.5f * p_.cell) / p_.cell;  // (narrower than the grid holds: as narrow as it can)
    const float cx = (x - x0()) / p_.cell, cy = (y - y0()) / p_.cell;
    const int i0 = std::max(0, static_cast<int>(std::ceil(cx - r))), i1 = std::min(n_ - 1, static_cast<int>(std::floor(cx + r)));
    const int j0 = std::max(0, static_cast<int>(std::ceil(cy - r))), j1 = std::min(n_ - 1, static_cast<int>(std::floor(cy + r)));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const float dx = (static_cast<float>(i) - cx) / r, dy = (static_cast<float>(j) - cy) / r, q = dx * dx + dy * dy;
            if (q >= 1.0f) continue;
            // (smooth at the rim; the integral over the circle of (1 - q)^2 (1 - 4 q) is 0: as much water goes down as comes up)
            const float v = height * (1.0f - q) * (1.0f - q) * (1.0f - 4.0f * q);
            const size_t at = static_cast<size_t>(j) * static_cast<size_t>(n_) + static_cast<size_t>(i);
            h_[at] += v;  // (both: moved, not pushed)
            prev_[at] += v;
        }
    quiet_ = false;
}

// orig: (none) — h'' = speed^2 laplacian(h), less the damping: the next height from this and the last one
void Waves::step() {
    if (quiet_) return;
    const int n = n_;
    const float side = k_ * (4.0f / 6.0f), diag = k_ * (1.0f / 6.0f), top = p_.max_height;
    for (int j = 1; j < n - 1; ++j) {
        const float* m = h_.data() + static_cast<ptrdiff_t>(j) * n;
        const float *u = m - n, *d = m + n, *p = prev_.data() + static_cast<ptrdiff_t>(j) * n;
        const float* keep = keep_.data();
        float* o = tmp_.data() + static_cast<ptrdiff_t>(j) * n;
        const float kj = keep[j];
        for (int i = 1; i < n - 1; ++i) {
            const float s = m[i - 1] + m[i + 1] + u[i] + d[i], c = u[i - 1] + u[i + 1] + d[i - 1] + d[i + 1];
            // (nine points: a ring stays a ring, where the plain five make it a diamond)
            const float lap = side * s + diag * c - (4.0f * side + 4.0f * diag) * m[i];
            const float k = std::min(keep[i], kj);
            float v = m[i] + (m[i] - p[i]) * k + lap;
            v = std::min(std::max(v, -top), top);
            o[i] = std::fabs(v) < 1e-9f ? 0.0f : v;  // (ahead of a ring's front: left to shrink, they become denormals, slow to work with)
        }
    }
    // (the rim: held flat; tmp_ may hold a scroll's or an older tick's values there)
    for (int i = 0; i < n; ++i) {
        const size_t N = static_cast<size_t>(n), I = static_cast<size_t>(i);
        tmp_[I] = tmp_[(N - 1) * N + I] = tmp_[I * N] = tmp_[I * N + N - 1] = 0.0f;
    }
    prev_.swap(h_);
    h_.swap(tmp_);
    // (two ticks in a row: water passing through flat on its way up is not at rest)
    const float high = highest(h_);
    if (foamy_ || high > 0.5f * kSteep * p_.cell) foam_step();
    if (!foamy_ && high < kFlat && highest(prev_) < kFlat) reset();
}

// orig: (none) — the foam: more on the crests that are steep, all of it fading and spreading a little
void Waves::foam_step() {
    const int n = n_;
    const float fade = std::exp(-std::log(2.0f) * p_.tick / std::max(p_.foam_half_life, 0.01f));
    const float per = 0.5f / p_.cell, low = kSteep * kSteep, over = 1.0f / (3.0f * low);
    for (int j = 1; j < n - 1; ++j) {
        const float* m = h_.data() + static_cast<ptrdiff_t>(j) * n;
        const float* f = foam_.data() + static_cast<ptrdiff_t>(j) * n;
        float* o = foam2_.data() + static_cast<ptrdiff_t>(j) * n;
        for (int i = 1; i < n - 1; ++i) {
            const float sx = (m[i + 1] - m[i - 1]) * per, sy = (m[i + n] - m[i - n]) * per;
            const float steep = std::min(std::max((sx * sx + sy * sy - low) * over, 0.0f), 1.0f);
            const float crest = std::min(std::max(m[i] * 12.0f, 0.0f), 1.0f);
            const float old = (0.96f * f[i] + 0.01f * (f[i - 1] + f[i + 1] + f[i - n] + f[i + n])) * fade;
            const float v = old + (1.0f - old) * steep * crest * kFoamIn;
            o[i] = v < 1e-3f ? 0.0f : v;
        }
    }
    foam_.swap(foam2_);  // (the rim of both is never written: 0)
    foamy_ = highest(foam_) > 0.0f;
}

// orig: (none)
void Waves::texels(std::vector<float>& out) const {
    const size_t cells = h_.size();
    out.resize(2 * cells);
    for (size_t i = 0; i < cells; ++i) out[2 * i] = h_[i], out[2 * i + 1] = foam_[i];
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
    for (int k = 0; k < 2; ++k) t.lo[k] = std::min({a[k], b[k], c[k]}), t.hi[k] = std::max({a[k], b[k], c[k]});
    for (int k = 0; k < 3; ++k) t.a[k] = a[k];
    tris_.push_back(t);
}

// orig: (none)
bool Surface::level(float x, float y, float z, float reach, float* out) const {
    bool found = false;
    for (const Tri& t : tris_) {
        if (x < t.lo[0] || y < t.lo[1] || x > t.hi[0] || y > t.hi[1]) continue;
        const float px = x - t.a[0], py = y - t.a[1];
        const float u = (px * t.v[1] - py * t.v[0]) * t.inv, v = (t.u[0] * py - t.u[1] * px) * t.inv;
        if (u < -1e-4f || v < -1e-4f || u + v > 1.0002f) continue;
        const float h = t.a[2] + u * t.du + v * t.dv;
        if (std::fabs(h - z) <= reach) reach = std::fabs(h - z), *out = h, found = true;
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

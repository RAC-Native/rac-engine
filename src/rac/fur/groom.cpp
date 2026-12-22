// Grooms (groom.h, docs/fur.md).
#include <rac/fur/groom.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace rac::fur {
namespace {

float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

bool normalize(Vec3& v) {
    const float l = std::sqrt(dot(v, v));
    if (!(l > 1e-6f)) return v = {}, false;
    for (float& x : v) x /= l;
    return true;
}

}  // namespace

bool Groom::parse(std::string_view text, Groom& out, std::string& error) {
    out = Groom{};
    bool mirror = false;
    std::istringstream in{std::string(text)};
    std::string line;
    for (int n = 1; std::getline(in, line); ++n) {
        if (const auto at = line.find('#'); at != std::string::npos) line.resize(at);
        std::istringstream ls(line);
        std::string key, extra;
        if (!(ls >> key)) continue;
        bool ok = true;
        if (key == "mirror") {
            std::string axis;
            ok = (ls >> axis) && axis == "y";
            mirror = true;
        } else if (key == "box") {
            Box b;
            for (float& x : b.lo) ls >> x;
            for (float& x : b.hi) ls >> x;
            ok = !ls.fail();
            for (std::size_t i = 0; i < 3; ++i)
                if (b.lo[i] > b.hi[i]) std::swap(b.lo[i], b.hi[i]);
            out.boxes_.push_back(b);
        } else if (key == "uv" || key == "bare") {
            Area a;
            a.bare = key == "bare";
            ls >> a.texture;
            for (float& x : a.r) ls >> x;
            ok = !ls.fail() && a.r[0] <= a.r[2] && a.r[1] <= a.r[3];
            out.areas_.push_back(a);
        } else if (key == "guide") {
            Guide g;
            for (float& x : g.pos) ls >> x;
            for (float& x : g.dir) ls >> x;
            ls >> g.length;
            ok = !ls.fail() && g.length >= 0.0f && std::isfinite(g.length);
            normalize(g.dir);
            out.guides_.push_back(g);
        } else {
            ok = false;
        }
        if (!ok || (ls >> extra)) return error = "line " + std::to_string(n) + ": not understood", out = Groom{}, false;
    }
    if (mirror) {
        const std::size_t n = out.guides_.size();
        for (std::size_t i = 0; i < n; ++i) {
            Guide g = out.guides_[i];
            if (g.pos[1] == 0.0f) continue;
            g.pos[1] = -g.pos[1];
            g.dir[1] = -g.dir[1];
            out.guides_.push_back(g);
        }
    }
    for (const Guide& g : out.guides_) out.max_length_ = std::max(out.max_length_, g.length);
    return true;
}

Hair Groom::at(const Vec3& pos, const Vec3& normal, int texture, float u, float v) const {
    if (guides_.empty()) return {};
    if (!boxes_.empty() && std::none_of(boxes_.begin(), boxes_.end(), [&](const Box& b) {
            for (std::size_t i = 0; i < 3; ++i)
                if (pos[i] < b.lo[i] || pos[i] > b.hi[i]) return false;
            return true;
        }))
        return {};
    u -= std::floor(u);
    v -= std::floor(v);
    bool limited = false, inside = false;
    for (const Area& a : areas_) {
        const bool in = a.texture == texture && u >= a.r[0] && u <= a.r[2] && v >= a.r[1] && v <= a.r[3];
        if (a.bare) {
            if (in) return {};
            continue;
        }
        limited = true;
        inside = inside || in;
    }
    if (limited && !inside) return {};
    // the guides by the inverse of their distance to the fourth: the nearest rules, no edge between two
    Hair h;
    double sum = 0.0;
    for (const Guide& g : guides_) {
        const Vec3 d = {pos[0] - g.pos[0], pos[1] - g.pos[1], pos[2] - g.pos[2]};
        const double d2 = static_cast<double>(dot(d, d)) + 1.0, w = 1.0 / (d2 * d2);
        for (std::size_t i = 0; i < 3; ++i) h.dir[i] += static_cast<float>(w * 1e8) * g.dir[i];
        h.length += static_cast<float>(w * 1e8) * g.length;
        sum += static_cast<double>(static_cast<float>(w * 1e8));
    }
    h.length = sum > 0.0 ? static_cast<float>(h.length / sum) : 0.0f;
    // along the surface
    const float along = dot(h.dir, normal);
    for (std::size_t i = 0; i < 3; ++i) h.dir[i] -= along * normal[i];
    normalize(h.dir);
    return h;
}

std::array<std::int8_t, 4> pack(const Hair& h, float max_length) {
    const auto snorm = [](float x) { return static_cast<std::int8_t>(std::lround(std::clamp(x, -1.0f, 1.0f) * 127.0f)); };
    return {snorm(h.dir[0]), snorm(h.dir[1]), snorm(h.dir[2]), snorm(max_length > 0.0f ? h.length / max_length : 0.0f)};
}

}  // namespace rac::fur

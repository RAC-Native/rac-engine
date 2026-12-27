// rac/scene/world_steps.cpp: see world_steps.h. Half-edge collapses: a corner goes to one next to it, with the triangles it has; every point the shape had (its corners,
// its edges' middles) stays with the nearest triangle that is left, so that the error is always against the whole shape and not the last step's
#include <rac/scene/world_steps.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace rac::scene {
namespace {

constexpr std::uint32_t kNone = 0xffffffffu;
// A point of a shape: its place, and its texture's in units of the shape (the range's mean density), so that a texture that slides counts as a surface that moves
struct Point {
    float v[5];
};
Point operator-(const Point& a, const Point& b) { return {{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2], a.v[3] - b.v[3], a.v[4] - b.v[4]}}; }
float dot(const Point& a, const Point& b) { return a.v[0] * b.v[0] + a.v[1] * b.v[1] + a.v[2] * b.v[2] + a.v[3] * b.v[3] + a.v[4] * b.v[4]; }
float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Point middle(const Point& a, const Point& b) {
    Point m;
    for (int i = 0; i < 5; ++i) m.v[i] = (a.v[i] + b.v[i]) * 0.5f;
    return m;
}
// The distance, squared, of a point from an edge / a triangle, by products alone (any number of dimensions)
float from_edge(const Point& p, const Point& a, const Point& b) {
    const Point ab = b - a, ap = p - a;
    const float l = dot(ab, ab), along = dot(ab, ap), all = dot(ap, ap);
    if (!(l > 0) || along <= 0) return all;
    return along >= l ? std::max(0.0f, all - 2 * along + l) : std::max(0.0f, all - along * along / l);
}
struct Face {
    Point a, ab, ac;
    float bb, bc, cc;
    Face() = default;
    Face(const Point& a_, const Point& b, const Point& c) : a(a_), ab(b - a_), ac(c - a_), bb(dot(ab, ab)), bc(dot(ab, ac)), cc(dot(ac, ac)) {}
    float from(const Point& p) const {
        const Point ap = p - a;
        const float pp = dot(ap, ap), d1 = dot(ab, ap), d2 = dot(ac, ap);
        const float det = bb * cc - bc * bc, s = cc * d1 - bc * d2, t = bb * d2 - bc * d1;
        if (det > 1e-12f * bb * cc && s >= 0 && t >= 0 && s + t <= det) return std::max(0.0f, pp - (s * d1 + t * d2) / det);
        // (outside: the nearest of its three edges)
        const auto edge = [](float l, float along, float all) { return !(l > 0) || along <= 0 ? all : along >= l ? all - 2 * along + l : all - along * along / l; };
        const float to_ab = edge(bb, d1, pp), to_ac = edge(cc, d2, pp);
        const float l = bb - 2 * bc + cc, qq = pp - 2 * d1 + bb, along = d2 - d1 - bc + bb;  // (from b, to c)
        return std::max(0.0f, std::min({to_ab, to_ac, edge(l, along, qq)}));
    }
};

class Shape {  // one range's
public:
    void load(const WorldMeshes& m, const Range& r);
    void step(float error);
    std::uint32_t triangles() const { return live_; }
    void put(std::vector<std::uint32_t>& out) const {
        for (std::size_t t = 0; t < alive_.size(); ++t)
            if (alive_[t])
                for (int i = 0; i < 3; ++i) out.push_back(corners_[tri_[3 * t + i]].vertex);
    }

private:
    struct Corner {
        Point at;
        std::uint32_t vertex, place, layer;
    };
    struct Rim {  // an edge that one triangle has: between two places, with the points of the whole shape's border it stands for
        std::uint32_t end[2], next[2];  // (its next in each one's list)
        std::uint32_t points;
    };
    std::vector<Corner> corners_;
    std::vector<std::uint32_t> tri_;    // three corners a triangle: the slots
    std::vector<std::uint8_t> alive_;
    std::vector<std::uint32_t> next_;   // the next slot at the same place
    std::vector<std::uint32_t> head_;   // a place's first slot
    std::vector<Point> points_;         // of the whole shape
    std::vector<std::uint32_t> point_next_, points_of_;  // a triangle's
    std::vector<Rim> rims_;
    std::vector<std::uint32_t> rim_of_;  // a place's first
    std::vector<Point> rim_points_;
    std::vector<std::uint32_t> rim_point_next_;
    std::vector<float> least_;          // no error (squared) under this moves a place, as long as nothing round it does
    std::uint32_t live_ = 0;
    // (one place's surroundings, while it is looked at)
    std::vector<std::uint32_t> star_, around_;
    std::vector<Face> faces_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> moves_, best_moves_;
    std::uint32_t rim_[2] = {kNone, kNone};

    std::uint32_t place(std::uint32_t slot) const { return corners_[tri_[slot]].place; }
    static std::uint32_t after(std::uint32_t slot) { return slot % 3 == 2 ? slot - 2 : slot + 1; }
    static std::uint32_t before(std::uint32_t slot) { return slot % 3 == 0 ? slot + 2 : slot - 1; }
    std::uint32_t across(std::uint32_t rim, std::uint32_t a) const { return rims_[rim].end[rims_[rim].end[0] == a]; }
    std::uint32_t& link(std::uint32_t rim, std::uint32_t a) { return rims_[rim].next[rims_[rim].end[0] != a]; }
    bool look(std::uint32_t a, float limit);
    float cost(std::uint32_t a, std::uint32_t b, float limit);
    void go(std::uint32_t a, std::uint32_t b);
};

void Shape::load(const WorldMeshes& m, const Range& r) {
    corners_.clear(), tri_.clear(), alive_.clear(), next_.clear(), head_.clear(), points_.clear(), point_next_.clear(), points_of_.clear();
    rims_.clear(), rim_points_.clear(), rim_point_next_.clear();
    live_ = 0;
    const auto vertex = [&](std::uint32_t i) -> const Vertex& { return m.vertices[static_cast<std::size_t>(std::int64_t{r.vertex_base} + i)]; };
    double area = 0, picture = 0;
    for (std::uint32_t i = 0; i + 2 < r.index_count; i += 3) {
        const Vertex &a = vertex(m.indices[r.first_index + i]), &b = vertex(m.indices[r.first_index + i + 1]), &c = vertex(m.indices[r.first_index + i + 2]);
        const float u[3] = {b.pos.x - a.pos.x, b.pos.y - a.pos.y, b.pos.z - a.pos.z}, v[3] = {c.pos.x - a.pos.x, c.pos.y - a.pos.y, c.pos.z - a.pos.z};
        const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        area += std::sqrt(dot3(n, n));
        picture += std::fabs((b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u));
    }
    const float density = picture > 0 ? static_cast<float>(std::sqrt(area / picture)) : 0.0f;
    struct Key {
        std::uint32_t w[6];
        bool operator==(const Key& o) const { return std::memcmp(w, o.w, sizeof w) == 0; }
    };
    struct Hash {
        std::size_t operator()(const Key& k) const {
            std::uint32_t h = 2166136261u;
            for (const std::uint32_t x : k.w) h = (h ^ x) * 16777619u, h ^= h >> 15;
            return h;
        }
    };
    static_assert(sizeof(float) == 4);
    const auto bits = [](float f) {
        f = f == 0.0f ? 0.0f : f;  // (one zero)
        std::uint32_t w;
        std::memcpy(&w, &f, 4);
        return w;
    };
    std::unordered_map<Key, std::uint32_t, Hash> places, corners;
    for (std::uint32_t i = 0; i + 2 < r.index_count; i += 3) {
        std::uint32_t t[3];
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t at = m.indices[r.first_index + i + k];
            const Vertex& v = vertex(at);
            const auto [p, fresh] = places.try_emplace(Key{{bits(v.pos.x), bits(v.pos.y), bits(v.pos.z), 0, 0, 0}}, static_cast<std::uint32_t>(head_.size()));
            if (fresh) head_.push_back(kNone);
            const auto [c, first] = corners.try_emplace(Key{{p->second, bits(v.u), bits(v.v), v.colours, v.layer, 1}}, static_cast<std::uint32_t>(corners_.size()));
            if (first) corners_.push_back({{{v.pos.x, v.pos.y, v.pos.z, v.u * density, v.v * density}}, at, p->second, v.layer});
            t[k] = c->second;
        }
        const std::uint32_t p[3] = {corners_[t[0]].place, corners_[t[1]].place, corners_[t[2]].place};
        if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;  // (a strip's turn: nothing to draw)
        alive_.push_back(1), ++live_;
        points_of_.push_back(kNone);
        for (int k = 0; k < 3; ++k) {
            const auto slot = static_cast<std::uint32_t>(tri_.size());
            tri_.push_back(t[k]);
            next_.push_back(head_[p[k]]);
            head_[p[k]] = slot;
        }
    }
    // the points: each corner and each edge's middle, once
    const auto keep = [&](std::uint32_t t, const Point& p) {
        point_next_.push_back(points_of_[t]);
        points_of_[t] = static_cast<std::uint32_t>(points_.size());
        points_.push_back(p);
    };
    std::vector<std::uint8_t> kept(corners_.size(), 0);
    for (std::uint32_t s = 0; s < tri_.size(); ++s) {
        const std::uint32_t a = tri_[s], b = tri_[after(s)];
        if (!kept[a]) kept[a] = 1, keep(s / 3, corners_[a].at);
        bool twice = false;
        for (std::uint32_t q = head_[corners_[a].place]; q != kNone && !twice; q = next_[q]) twice = q < s && tri_[q] == a && tri_[before(q)] == b;  // (an earlier triangle's other side of it)
        if (!twice) keep(s / 3, middle(corners_[a].at, corners_[b].at));
    }
    // the borders
    rim_of_.assign(head_.size(), kNone);
    for (std::uint32_t s = 0; s < tri_.size(); ++s) {
        const std::uint32_t a = place(s), b = place(after(s));
        std::uint32_t n = 0;
        for (std::uint32_t q = head_[a]; q != kNone; q = next_[q]) n += place(after(q)) == b || place(before(q)) == b;
        if (n != 1) continue;
        const auto id = static_cast<std::uint32_t>(rims_.size());
        rims_.push_back({{a, b}, {rim_of_[a], rim_of_[b]}, kNone});
        rim_of_[a] = rim_of_[b] = id;
        const Point &p = corners_[tri_[s]].at, &q = corners_[tri_[after(s)]].at;
        for (const Point& x : {p, q, middle(p, q)}) {
            rim_point_next_.push_back(rims_[id].points);
            rims_[id].points = static_cast<std::uint32_t>(rim_points_.size());
            rim_points_.push_back({{x.v[0], x.v[1], x.v[2], 0, 0}});
        }
    }
    least_.assign(head_.size(), 0.0f);
}

// The error, squared, of `a` going to `b`; over `limit`: some of it, no more than it is; kNever when it may not. Leaves the corners' moves
constexpr float kNever = 3.0e38f;
float Shape::cost(std::uint32_t a, std::uint32_t b, float limit) {
    std::uint32_t other = kNone;
    if (rim_[0] != kNone) {  // (a border's place goes along the border)
        const std::uint32_t p = across(rim_[0], a), q = across(rim_[1], a);
        if ((b != p && b != q) || p == q) return kNever;
        other = b == p ? q : p;
        for (std::uint32_t r = rim_of_[b]; r != kNone; r = link(r, b))
            if (across(r, b) == other) return kNever;  // (a hole would close, or nothing be left)
    }
    moves_.clear();
    const auto known = [&](std::uint32_t c) {
        for (const auto& m : moves_)
            if (m.first == c) return m.second;
        return kNone;
    };
    bool left = false;
    for (const std::uint32_t s : star_) {
        const std::uint32_t n = after(s), p = before(s);
        const std::uint32_t to = place(n) == b ? n : place(p) == b ? p : kNone;
        if (to == kNone) left = true;
        else if (known(tri_[s]) == kNone) moves_.emplace_back(tri_[s], tri_[to]);
    }
    if (!left) return kNever;
    faces_.clear();
    for (const std::uint32_t s : star_) {
        const std::uint32_t n = after(s), p = before(s);
        if (place(n) == b || place(p) == b) continue;
        const Corner& c = corners_[tri_[s]];
        std::uint32_t to = known(tri_[s]);
        if (to == kNone) {  // (no edge of its own to follow: the corner there that is nearest in the picture)
            float best = kNever;
            for (std::uint32_t q = head_[b]; q != kNone; q = next_[q]) {
                const Corner& o = corners_[tri_[q]];
                const Point d = o.at - c.at;
                if (const float l = d.v[3] * d.v[3] + d.v[4] * d.v[4]; o.layer == c.layer && l < best) best = l, to = tri_[q];
            }
            if (to == kNone) return kNever;
            moves_.emplace_back(tri_[s], to);
        }
        const Point &x = c.at, &y = corners_[tri_[n]].at, &z = corners_[tri_[p]].at, &w = corners_[to].at;
        const auto normal = [](const Point& e, const Point& f, const Point& g, float* o) {
            const float u[3] = {f.v[0] - e.v[0], f.v[1] - e.v[1], f.v[2] - e.v[2]}, v[3] = {g.v[0] - e.v[0], g.v[1] - e.v[1], g.v[2] - e.v[2]};
            o[0] = u[1] * v[2] - u[2] * v[1], o[1] = u[2] * v[0] - u[0] * v[2], o[2] = u[0] * v[1] - u[1] * v[0];
        };
        float was[3], is[3];
        normal(x, y, z, was), normal(w, y, z, is);
        const float turn = dot3(was, is), l = dot3(is, is);
        if (!(l > 0) || turn < 0 || turn * turn < 0.04f * dot3(was, was) * l) return kNever;  // (turned over, or nearly)
        faces_.emplace_back(w, y, z);
    }
    float worst = 0;
    const auto within = [&](const Point& p) {
        float d = kNever;
        for (const Face& f : faces_)
            if (d = std::min(d, f.from(p)); d <= worst) return true;
        worst = d;
        return d <= limit;
    };
    for (const std::uint32_t s : star_)  // (its own corners first: most of what may not go is known from them)
        if (!within(corners_[tri_[s]].at)) return worst;
    for (const std::uint32_t s : star_)
        for (std::uint32_t q = points_of_[s / 3]; q != kNone; q = point_next_[q])
            if (!within(points_[q])) return worst;
    if (other != kNone) {
        Point p = corners_[tri_[head_[b]]].at, q = corners_[tri_[head_[other]]].at;
        p.v[3] = p.v[4] = q.v[3] = q.v[4] = 0;
        for (const std::uint32_t r : rim_)
            for (std::uint32_t k = rims_[r].points; k != kNone; k = rim_point_next_[k]) {
                worst = std::max(worst, from_edge(rim_points_[k], p, q));
                if (worst > limit) return worst;
            }
    }
    return worst;
}

// `a` to `b`, by moves_
void Shape::go(std::uint32_t a, std::uint32_t b) {
    if (rim_[0] != kNone) {  // the two borders become one
        const std::uint32_t gone = across(rim_[0], a) == b ? rim_[0] : rim_[1], stays = gone == rim_[0] ? rim_[1] : rim_[0];
        for (std::uint32_t k = rims_[gone].points; k != kNone;) {
            const std::uint32_t n = rim_point_next_[k];
            rim_point_next_[k] = rims_[stays].points, rims_[stays].points = k, k = n;
        }
        std::uint32_t* at = &rim_of_[b];
        while (*at != gone) at = &link(*at, b);
        *at = link(gone, b);
        const int e = rims_[stays].end[0] == a ? 0 : 1;
        rims_[stays].end[e] = b, rims_[stays].next[e] = rim_of_[b], rim_of_[b] = stays;
        rim_of_[a] = kNone;
    }
    std::uint32_t points = kNone;
    for (const std::uint32_t s : star_) {
        for (std::uint32_t q = points_of_[s / 3]; q != kNone;) {
            const std::uint32_t n = point_next_[q];
            point_next_[q] = points, points = q, q = n;
        }
        points_of_[s / 3] = kNone;
    }
    faces_.clear();
    std::size_t kept = 0;
    for (const std::uint32_t s : star_) {
        const std::uint32_t n = after(s), p = before(s);
        if (place(n) == b || place(p) == b) {
            alive_[s / 3] = 0, --live_;
            for (const std::uint32_t q : {n, p}) {  // (out of its other places' lists)
                std::uint32_t* at = &head_[place(q)];
                while (*at != q) at = &next_[*at];
                *at = next_[q];
            }
            continue;
        }
        for (const auto& m : moves_)
            if (m.first == tri_[s]) {
                tri_[s] = m.second;
                break;
            }
        faces_.emplace_back(corners_[tri_[s]].at, corners_[tri_[n]].at, corners_[tri_[p]].at);
        star_[kept++] = s;
    }
    star_.resize(kept);
    head_[a] = kNone;
    for (const std::uint32_t s : star_) next_[s] = head_[b], head_[b] = s;
    for (std::uint32_t q = points; q != kNone;) {
        const std::uint32_t n = point_next_[q];
        float best = kNever;
        std::uint32_t to = star_[0] / 3;
        for (std::size_t k = 0; k < kept; ++k)
            if (const float d = faces_[k].from(points_[q]); d < best) best = d, to = star_[k] / 3;
        point_next_[q] = points_of_[to], points_of_[to] = q, q = n;
    }
}

bool Shape::look(std::uint32_t a, float limit) {
    star_.clear(), around_.clear();
    for (std::uint32_t s = head_[a]; s != kNone; s = next_[s]) {
        star_.push_back(s);
        for (const std::uint32_t q : {place(after(s)), place(before(s))})
            if (std::find(around_.begin(), around_.end(), q) == around_.end()) around_.push_back(q);
    }
    rim_[0] = rim_of_[a], rim_[1] = rim_[0] != kNone ? link(rim_[0], a) : kNone;
    least_[a] = kNever;
    if (rim_[0] != kNone && (rim_[1] == kNone || link(rim_[1], a) != kNone)) return false;  // (where more than two borders meet: it stays)
    float best = limit;
    std::uint32_t to = kNone;
    for (const std::uint32_t b : around_)
        if (const float c = cost(a, b, best); c <= best) {
            best = c, to = b;
            best_moves_.swap(moves_);
            if (c == 0) break;
        } else {
            least_[a] = std::min(least_[a], c);
        }
    if (to == kNone) return false;
    moves_.swap(best_moves_);
    go(a, to);
    for (const std::uint32_t q : around_) least_[q] = 0;
    return true;
}

void Shape::step(float error) {
    const float limit = error * error;
    for (bool more = true; more;) {
        more = false;
        for (std::uint32_t a = 0; a < head_.size(); ++a) {
            if (least_[a] <= limit && head_[a] != kNone) more |= look(a, limit);
        }
    }
}
}  // namespace

bool world_steps(const WorldLevel& level, const WorldMeshes& m, WorldSteps& out, const std::atomic<bool>* stop) {
    out.indices.clear();
    out.ranges.assign(m.ranges.size() * kWorldSteps, {});
    out.shapes.assign(level.classes.size() * kWorldSteps, 0);
    Shape shape;
    for (std::size_t c = 0; c < level.classes.size(); ++c) {
        const WorldClass& k = level.classes[c];
        if (k.kind == WorldKind::Terrain || k.instance_count == 0 || k.mesh >= m.meshes.size()) continue;
        if (k.mesh < m.shines.size() && m.shines[k.mesh].part[0].count != 0) continue;  // (what mirrors is drawn over the shape itself, at its depth)
        // (the class's bounds in its own units: its instances' are those times how large they are placed)
        const Placement& p = level.placements[k.first_instance];
        const float size = std::sqrt(p.ax.x * p.ax.x + p.ax.y * p.ax.y + p.ax.z * p.ax.z);
        const float radius = size > 0 ? level.instances[k.first_instance].bounds.radius / size : 0.0f;
        const Mesh::Span& span = m.meshes[k.mesh].part[0];
        if (!(radius > 0) || span.count == 0) continue;
        std::uint32_t whole = 0, steps[kWorldSteps] = {};
        for (std::uint32_t r = span.first; r < span.first + span.count; ++r) {
            shape.load(m, m.ranges[r]);
            whole += m.ranges[r].index_count / 3;
            for (std::uint32_t n = 0; n < kWorldSteps; ++n) {
                if (stop != nullptr && stop->load(std::memory_order_relaxed)) return false;
                shape.step(radius * kWorldStep * static_cast<float>(1u << n));
                IndexRange& o = out.ranges[r * kWorldSteps + n];
                o.first_index = static_cast<std::uint32_t>(out.indices.size());
                shape.put(out.indices);
                o.index_count = static_cast<std::uint32_t>(out.indices.size()) - o.first_index;
                steps[n] += shape.triangles();
            }
        }
        // (one that draws nearly as much as the one before is not worth a draw of its own)
        std::uint32_t last = whole;
        std::uint8_t shown = 0;
        for (std::uint32_t n = 0; n < kWorldSteps; ++n) {
            if (4 * steps[n] <= 3 * last) shown = static_cast<std::uint8_t>(n + 1), last = steps[n];
            out.shapes[c * kWorldSteps + n] = shown;
        }
    }
    return true;
}
}  // namespace rac::scene

// tests/scene/world_shapes_test.cpp: the small vertices (rac/scene/world_still.h) and the plainer shapes (world_steps.h) of made-up meshes, and the
// step a view draws a thing in. run.sh builds and runs it.
#include <rac/scene/world_cull.h>
#include <rac/scene/world_steps.h>
#include <rac/scene/world_still.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <set>
#include <vector>

using namespace rac::scene;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    if (!ok) ++g_bad, std::printf("FAIL %s\n", what);
}

struct Meshes {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Range> ranges;
    std::vector<Mesh> meshes;
    std::vector<WorldClass> classes;
    std::vector<WorldInstance> instances;
    std::vector<Placement> placements;
    WorldLevel level() const { return {classes, instances, placements, {}, 1}; }
    WorldMeshes view() const {
        WorldMeshes m;
        m.vertices = vertices, m.indices = indices, m.ranges = ranges, m.meshes = meshes;
        return m;
    }
    // A sheet of n x n quads, each corner put where `at` says: one class of one range, one instance of it
    void sheet(int n, const std::function<Vec3(float, float)>& at) {
        const auto grid = [](float v, float by) { return std::round(v * by) / by; };
        Range r;
        r.first_index = static_cast<std::uint32_t>(indices.size());
        r.vertex_base = static_cast<std::int32_t>(vertices.size());
        float radius = 0;
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) {
                const float s = static_cast<float>(i) / static_cast<float>(n), t = static_cast<float>(j) / static_cast<float>(n);
                Vertex v{};
                const Vec3 p = at(s, t);
                v.pos = {grid(p.x, 1024), grid(p.y, 1024), grid(p.z, 1024)}, v.u = grid(s, 4096), v.v = grid(t, 4096);
                v.colours = 1u << 31 | static_cast<std::uint32_t>((i + j) % 24);
                v.layer = 3;
                radius = std::max(radius, std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z));
                vertices.push_back(v);
            }
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const auto k = static_cast<std::uint32_t>(j * (n + 1) + i), w = static_cast<std::uint32_t>(n + 1);
                for (const std::uint32_t c : {k, k + 1, k + w, k + w, k + 1, k + w + 1, k, k, k + 1}) indices.push_back(c);  // (the last: a strip's turn, nothing)
            }
        r.index_count = static_cast<std::uint32_t>(indices.size()) - r.first_index;
        WorldClass c;
        c.kind = WorldKind::Shrub;
        c.mesh = static_cast<std::uint32_t>(meshes.size());
        c.first_instance = static_cast<std::uint32_t>(instances.size()), c.instance_count = 1;
        classes.push_back(c);
        Mesh m;
        m.part[0] = {static_cast<std::uint32_t>(ranges.size()), 1};
        ranges.push_back(r), meshes.push_back(m);
        Placement p;
        p.ax = {0.5f, 0, 0}, p.ay = {0, 0.5f, 0}, p.az = {0, 0, 0.5f};
        placements.push_back(p);
        WorldInstance in;
        in.bounds.radius = radius * 0.5f;
        instances.push_back(in);
    }
};
bool one_place(const Vertex& a, const Vertex& b) { return a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z; }  // (two of a triangle's corners: it draws nothing)
struct P5 {
    double v[5];
};
double dot(const P5& a, const P5& b) {
    double s = 0;
    for (int i = 0; i < 5; ++i) s += a.v[i] * b.v[i];
    return s;
}
P5 mix(const P5& a, const P5& b, double t) {
    P5 r;
    for (int i = 0; i < 5; ++i) r.v[i] = a.v[i] + (b.v[i] - a.v[i]) * t;
    return r;
}
double apart(const P5& a, const P5& b) {
    P5 d;
    for (int i = 0; i < 5; ++i) d.v[i] = a.v[i] - b.v[i];
    return std::sqrt(dot(d, d));
}
// The distance of `p` from a triangle, by halving: slow, and nothing of world_steps.cpp's way
double from_triangle(const P5& p, const P5& a, const P5& b, const P5& c) {
    const auto on = [&](const P5& s, const P5& e) {
        double lo = 0, hi = 1;
        for (int i = 0; i < 28; ++i) {
            const double x = lo + (hi - lo) / 3, y = hi - (hi - lo) / 3;
            (apart(p, mix(s, e, x)) < apart(p, mix(s, e, y)) ? hi : lo) = apart(p, mix(s, e, x)) < apart(p, mix(s, e, y)) ? y : x;
        }
        return apart(p, mix(s, e, lo));
    };
    double lo = 0, hi = 1;
    for (int i = 0; i < 28; ++i) {
        const double x = lo + (hi - lo) / 3, y = hi - (hi - lo) / 3;
        if (on(mix(a, b, x), mix(a, c, x)) < on(mix(a, b, y), mix(a, c, y))) hi = y;
        else lo = x;
    }
    return on(mix(a, b, lo), mix(a, c, lo));
}

void small_vertices(Meshes m) {
    // (a range with a number that 16 bits do not hold)
    m.sheet(2, [](float s, float t) { return Vec3{s * 40.0f, t, 0}; });
    StillMeshes still;
    still_meshes(m.level(), m.view(), still);
    check(still.ranges.size() == m.ranges.size() && still.ranges.back().index_count == 0, "small vertices: none where one does not fit");
    bool same = true;
    std::size_t given = 0;
    for (std::size_t k = 0; k + 1 < m.ranges.size(); ++k) {
        std::uint32_t at = still.ranges[k].first_index;
        for (std::uint32_t i = 0; i < m.ranges[k].index_count; i += 3) {
            const auto corner = [&](std::uint32_t j) -> const Vertex& { return m.vertices[static_cast<std::size_t>(m.ranges[k].vertex_base) + m.indices[m.ranges[k].first_index + i + j]]; };
            if (one_place(corner(0), corner(1)) || one_place(corner(1), corner(2)) || one_place(corner(0), corner(2))) continue;
            for (std::uint32_t j = 0; j < 3; ++j) {
                const StillVertex& v = still.vertices[still.indices[at++]];
                const auto half = [](std::uint32_t w, int s) { return static_cast<float>(static_cast<std::int16_t>(w >> s & 0xffffu)); };
                const Vertex& o = corner(j);
                same &= half(v.xy, 0) / 1024 == o.pos.x && half(v.xy, 16) / 1024 == o.pos.y && half(v.z_layer, 0) / 1024 == o.pos.z && half(v.uv, 0) / 4096 == o.u && half(v.uv, 16) / 4096 == o.v &&
                        v.z_layer >> 16 == o.layer && v.colour == (o.colours & 0x7fffffffu);
            }
        }
        same &= at == still.ranges[k].first_index + still.ranges[k].index_count;
        given += m.ranges[k].index_count;
    }
    check(same, "small vertices: every corner as it was, in its order, without the triangles of nothing");
    check(still.vertices.size() < given, "small vertices: the same one once");
}

void plainer_shapes(const Meshes& m) {
    WorldSteps s;
    check(world_steps(m.level(), m.view(), s), "plainer shapes: worked out");
    check(s.ranges.size() == m.ranges.size() * kWorldSteps && s.shapes.size() == m.classes.size() * kWorldSteps, "plainer shapes: as many as told");
    check(s.ranges[0].index_count == 6 && s.shapes[0] == 1, "plainer shapes: a flat sheet in two triangles at once");
    for (std::size_t k = 0; k < m.classes.size(); ++k) {
        const Range& r = m.ranges[m.meshes[m.classes[k].mesh].part[0].first];
        const auto v = [&](std::uint32_t i) -> const Vertex& { return m.vertices[static_cast<std::size_t>(r.vertex_base) + i]; };
        const std::set<std::uint32_t> own(m.indices.begin() + r.first_index, m.indices.begin() + r.first_index + r.index_count);
        // (the texture's units: as many of the shape's as its triangles have on the mean)
        double area = 0, area_uv = 0;
        for (std::uint32_t i = r.first_index; i < r.first_index + r.index_count; i += 3) {
            const Vertex &a = v(m.indices[i]), &b = v(m.indices[i + 1]), &c = v(m.indices[i + 2]);
            const double x1 = b.pos.x - a.pos.x, y1 = b.pos.y - a.pos.y, z1 = b.pos.z - a.pos.z, x2 = c.pos.x - a.pos.x, y2 = c.pos.y - a.pos.y, z2 = c.pos.z - a.pos.z;
            const double cx = y1 * z2 - z1 * y2, cy = z1 * x2 - x1 * z2, cz = x1 * y2 - y1 * x2;
            area += std::sqrt(cx * cx + cy * cy + cz * cz), area_uv += std::fabs(double(b.u - a.u) * (c.v - a.v) - double(b.v - a.v) * (c.u - a.u));
        }
        const double by = area_uv > 0 ? std::sqrt(area / area_uv) : 0;
        const auto point = [&](std::uint32_t i) { return P5{{v(i).pos.x, v(i).pos.y, v(i).pos.z, v(i).u * by, v(i).v * by}}; };
        const double radius = 2.0 * m.instances[m.classes[k].first_instance].bounds.radius;  // (placed at half its size)
        std::uint32_t last = r.index_count;
        bool corners = true, fewer = true;
        double worst = 0;
        for (std::uint32_t n = 0; n < kWorldSteps; ++n) {
            const IndexRange& o = s.ranges[(static_cast<std::size_t>(&r - m.ranges.data())) * kWorldSteps + n];
            fewer &= o.index_count <= last, last = o.index_count;
            for (std::uint32_t i = 0; i < o.index_count; ++i) corners &= own.count(s.indices[o.first_index + i]) != 0;
            if (n % 3 != 1) continue;  // (three of the steps: this is slow)
            const double error = radius * double{kWorldStep} * (1u << n);
            for (std::uint32_t i = r.first_index; i < r.first_index + r.index_count; i += 9) {
                if (one_place(v(m.indices[i]), v(m.indices[i + 1])) || one_place(v(m.indices[i + 1]), v(m.indices[i + 2])) || one_place(v(m.indices[i]), v(m.indices[i + 2]))) continue;
                for (const P5& p : {point(m.indices[i]), mix(point(m.indices[i]), point(m.indices[i + 1]), 0.5)}) {
                    double d = 1e9;
                    for (std::uint32_t q = 0; q < o.index_count && d > error; q += 3)
                        d = std::min(d, from_triangle(p, point(s.indices[o.first_index + q]), point(s.indices[o.first_index + q + 1]), point(s.indices[o.first_index + q + 2])));
                    worst = std::max(worst, d / error);
                }
            }
        }
        check(corners, "plainer shapes: of the range's own corners");
        check(fewer, "plainer shapes: no more triangles than the step before");
        check(worst <= 1.001, "plainer shapes: no corner and no edge's middle farther than the error");
        for (std::uint32_t n = 1; n < kWorldSteps; ++n) check(s.shapes[k * kWorldSteps + n] >= s.shapes[k * kWorldSteps + n - 1] && s.shapes[k * kWorldSteps + n] <= n + 1, "plainer shapes: never finer farther away");
    }
    std::atomic<bool> stop{true};
    check(!world_steps(m.level(), m.view(), s, &stop), "plainer shapes: stopped");

    // (the same in the small vertices)
    WorldMeshes with = m.view();
    world_steps(m.level(), m.view(), s);
    with.step_indices = s.indices, with.step_ranges = s.ranges;
    StillMeshes still, alone;
    still_meshes(m.level(), with, still);
    still_meshes(m.level(), m.view(), alone);
    check(still.vertices == alone.vertices && still.indices == alone.indices && alone.steps.empty(), "small vertices: the same with the plainer shapes");
    bool same = still.steps.size() == s.ranges.size();
    for (std::size_t n = 0; same && n < s.ranges.size(); ++n) {
        same &= still.steps[n].index_count == s.ranges[n].index_count;
        const auto base = static_cast<std::size_t>(m.ranges[n / kWorldSteps].vertex_base);
        for (std::uint32_t i = 0; same && i < s.ranges[n].index_count; ++i) {
            StillVertex v;
            same &= still_vertex(m.vertices[base + s.indices[s.ranges[n].first_index + i]], v) && v == still.vertices[still.step_indices[still.steps[n].first_index + i]];
        }
    }
    check(same, "small vertices: the plainer shapes' corners are theirs");
}

void chosen() {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> far(3, 3000), size(0.1f, 2);
    std::vector<WorldClass> classes(1);
    std::vector<WorldInstance> instances;
    std::vector<Placement> placements;
    classes[0].kind = WorldKind::Shrub;
    for (std::uint32_t n = 0; n < kWorldSteps; ++n) classes[0].steps[n] = static_cast<std::uint8_t>(n + 1);
    for (int i = 0; i < 4000; ++i) {
        WorldInstance in;
        in.bounds = {{0, 0, far(rng)}, size(rng)};
        in.distance = 1e6f;
        instances.push_back(in);
        Placement p;
        p.pos = in.bounds.centre;
        placements.push_back(p);
    }
    classes[0].instance_count = static_cast<std::uint32_t>(instances.size());
    const WorldLevel level{classes, instances, placements, {}, 1};
    View v;
    v.draw_distance = v.lod_distance = 0;
    DrawList d;
    cull_world(level, v, d);
    check(d.groups.size() == 1 && d.groups[0].step == 0, "steps: none of them asked, none drawn");
    v.detail_error = 0.5f * 2 * v.tan_x / 1920;
    cull_world(level, v, d);
    std::vector<int> seen(instances.size(), 0);
    bool under = true, plainest = true;
    for (const Group& g : d.groups)
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i) {
            const Sphere& b = instances[d.items[i].instance].bounds;
            const float allowed = (b.centre.z - b.radius) * v.detail_error, first = b.radius * kWorldStep;
            ++seen[d.items[i].instance];
            under &= g.step == 0 || first * static_cast<float>(1u << (g.step - 1)) <= allowed * 1.0001f;
            plainest &= g.step == kWorldSteps || first * static_cast<float>(1u << g.step) >= allowed * 0.9999f;
        }
    check(under, "steps: under the error asked at the nearest point's depth");
    check(plainest, "steps: the plainest of those");
    check(d.groups.size() > 4 && std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; }), "steps: each thing once");
}
}  // namespace

int main() {
    Meshes m;
    m.sheet(8, [](float s, float t) { return Vec3{4 * s - 2, 4 * t - 2, 1}; });
    m.sheet(12, [](float s, float t) { return Vec3{2 * std::cos(6.2831853f * s) * std::sin(3.1415927f * t), 2 * std::sin(6.2831853f * s) * std::sin(3.1415927f * t), 2 * std::cos(3.1415927f * t)}; });
    m.sheet(12, [](float s, float t) { return Vec3{8 * s - 4, 8 * t - 4, std::sin(9 * s) * std::cos(7 * t)}; });
    small_vertices(m);
    plainer_shapes(m);
    chosen();
    std::printf("world_shapes_test: %s\n", g_bad == 0 ? "ok" : "FAILED");
    return g_bad != 0;
}

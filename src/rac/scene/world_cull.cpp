// rac/scene/world_cull.cpp: see world_cull.h.
#include <rac/scene/cast.h>
#include <rac/scene/view_push.h>
#include <rac/scene/world_cull.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace rac::scene {
namespace {

Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

constexpr float kNoLimit = 3.0e38f;
// An option's distance: 0 is no limit
float scaled(float distance, float scale) { return scale > 0.0f ? std::min(distance * scale, kNoLimit) : kNoLimit; }

struct Frustum {
    const View& v;
    float kx, ky;  // the side planes' lengths: a sphere's reach along x / y at a plane
    explicit Frustum(const View& view)
        : v(view), kx(std::sqrt(1.0f + view.tan_x * view.tan_x)), ky(std::sqrt(1.0f + view.tan_y * view.tan_y)) {}
    Vec3 to_view(const Vec3& p) const {
        const Vec3 d = sub(p, v.eye);
        return {dot(d, v.right), dot(d, v.up), dot(d, v.forward)};
    }
    enum Where { Outside, Across, Inside };
    Where sphere(const Vec3& c, float r) const {
        if (c.z + r <= v.near_z) return Outside;
        const float x = v.tan_x * c.z - std::fabs(c.x), y = v.tan_y * c.z - std::fabs(c.y);
        if (x < -kx * r || y < -ky * r) return Outside;
        return x >= kx * r && y >= ky * r && c.z - r >= v.near_z ? Inside : Across;
    }
    // Every corner of the box, placed, beyond one same plane
    bool box_outside(const Box& box, const Placement& p) const {
        unsigned all = 0x1f;
        for (const Vec3& k : box.corner) {
            const Vec3 w{p.ax.x * k.x + p.ay.x * k.y + p.az.x * k.z + p.pos.x, p.ax.y * k.x + p.ay.y * k.y + p.az.y * k.z + p.pos.y,
                         p.ax.z * k.x + p.ay.z * k.y + p.az.z * k.z + p.pos.z};
            const Vec3 e = to_view(w);
            const float tx = v.tan_x * e.z, ty = v.tan_y * e.z;
            all &= (e.x > tx ? 1u : 0u) | (-e.x > tx ? 2u : 0u) | (e.y > ty ? 4u : 0u) | (-e.y > ty ? 8u : 0u) | (e.z < v.near_z ? 16u : 0u);
            if (all == 0) return false;
        }
        return true;
    }
    // Whether a corner of the box (in the world) is nearer than the near plane, or farther to a side than the GS could draw: four times
    // the picture's half. The games draw such a chunk of the ground with the program that clips, and that one knows detail 0 alone
    bool box_clipped(const Box& box, float* nearest = nullptr) const {
        constexpr float kGuard = 4.0f;
        bool clipped = false;
        if (nearest) *nearest = kNoLimit;
        for (const Vec3& k : box.corner) {
            const Vec3 e = to_view(k);
            if (nearest) *nearest = std::min(*nearest, e.z);
            clipped |= e.z < v.near_z || std::fabs(e.x) > kGuard * v.tan_x * e.z || std::fabs(e.y) > kGuard * v.tan_y * e.z;
            if (clipped && !nearest) break;
        }
        return clipped;
    }
};

// Which of its details a thing at depth d is drawn in, and how far it is on its way to the next
template <class Put>
void tie_detail(std::uint32_t i, float d, const float lod[3], const Put& put) {
    if (d <= lod[0]) put(Part::Detail0, {i, 0.0f, 1.0f});
    else if (d > lod[2]) put(Part::Detail2, {i, 0.0f, 1.0f});
    else if (d <= lod[1]) put(Part::Detail0, {i, (d - lod[0]) / (lod[1] - lod[0]), 1.0f});
    else put(Part::Detail1, {i, (d - lod[1]) / (lod[2] - lod[1]), 1.0f});
}
// (a chunk of the ground's: `from` .. `to` the depths it takes, `clipped` Frustum::box_clipped)
template <class Put>
void chunk_detail(std::uint32_t i, bool far, bool clipped, float from, float to, const float lod[3], const Put& put) {
    if (clipped) put(Part::Detail0, {i, to >= lod[0] ? 1.0f : 0.0f, 1.0f});
    else if (far || from >= lod[2]) put(Part::Detail2, {i, 0.0f, 1.0f});
    else if (to >= lod[2] || from >= lod[1]) put(Part::Detail1, {i, 1.0f, 1.0f});  // (its vertices morph all along this stretch)
    else put(Part::Detail0, {i, to >= lod[0] ? 1.0f : 0.0f, 1.0f});
}

// The shape a thing is drawn in: the plainest that is no farther from its own than the view allows where its nearest point is
std::uint8_t step_of(const WorldClass& c, const View& view, float depth, float radius) {
    const float allowed = view.detail_error * (depth - radius), first = kWorldStep * radius;
    if (!(allowed >= first) || !(first > 0.0f)) return 0;
    const std::uint32_t twice = (std::bit_cast<std::uint32_t>(allowed / first) >> 23) - 127;  // (how many times the first step's error doubles)
    return c.steps[std::min(twice, kWorldSteps - 1)];
}

constexpr std::size_t kLists = 8;  // a class's lists: its parts, opaque then faded; then the plainer shapes of its first
constexpr float kFade = 8.0f;  // the depth a shrub and its stand-in cross over, and a shrub fades out over (its stand-in alone: twice that)

}  // namespace

void cull_world(const WorldLevel& level, const View& view, DrawList& out) {
    static thread_local std::vector<Item> lists[kLists + kWorldSteps];  // (static, as every one here: a Wii U build defines thread_local away)
    static thread_local std::vector<Item> faded_items;
    static thread_local std::vector<Group> faded;
    out.items.clear();
    out.groups.clear();
    out.covering.clear();
    out.covering_chunks.clear();
    out.tested = out.visible = 0;
    faded_items.clear();
    faded.clear();
    const Frustum f(view);

    for (std::uint32_t ci = 0; ci < level.classes.size(); ++ci) {
        const WorldClass& c = level.classes[ci];
        if (c.hidden) continue;
        for (auto& l : lists) l.clear();
        float nearest = 0;
        bool morphs[kLists + kWorldSteps] = {};
        std::uint8_t step = 0;  // (the one at hand's)
        const auto put = [&](Part p, Item it) {
            it.nearest = nearest;
            std::size_t k = static_cast<std::size_t>(p) + (it.alpha < 1.0f ? 4 : 0);
            if (k == 0 && step != 0 && !(it.morph > 0.0f)) k = kLists + step - 1;
            morphs[k] |= it.morph > 0.0f;
            lists[k].push_back(it);
        };
        const float lod[3] = {scaled(c.lod[0], view.lod_distance), scaled(c.lod[1], view.lod_distance), scaled(c.lod[2], view.lod_distance)};

        for (std::uint32_t i = c.first_instance; i < c.first_instance + c.instance_count; ++i) {
            const WorldInstance& in = level.instances[i];
            ++out.tested;
            if (in.zone_groups == 0) continue;
            if (!view.zones.empty() && (in.zone >= view.zones.size() || (view.zones[in.zone] & in.zone_groups) == 0)) continue;
            if (cut_away(view, in.bounds)) continue;
            const Vec3 e = f.to_view(in.bounds.centre);
            const float limit = scaled(std::min(in.distance, c.max_distance), view.draw_distance);
            const bool terrain = c.kind == WorldKind::Terrain;
            if (e.z - (terrain ? in.bounds.radius : 0.0f) > limit) continue;  // (a chunk goes when all of it is too far)
            const Frustum::Where w = f.sphere(e, in.bounds.radius);
            if (w == Frustum::Outside) continue;
            nearest = e.z - in.bounds.radius;
            if (w == Frustum::Across && c.kind == WorldKind::Tie && f.box_outside(c.box, level.placements[i])) continue;
            if (terrain) {
                const Box& box = level.boxes[c.first_box + (i - c.first_instance)];
                if (w == Frustum::Across && f.box_outside(box, Placement{})) continue;
                ++out.visible;
                const bool clipped = w == Frustum::Across && f.box_clipped(box, &nearest);
                chunk_detail(i, in.far_switch != 0.0f, clipped, e.z - in.bounds.radius, e.z + in.bounds.radius, lod, put);
                continue;
            }
            const float d = std::max(0.0f, e.z);
            step = view.detail_error > 0.0f ? step_of(c, view, e.z, in.bounds.radius) : std::uint8_t{0};
            if (c.kind == WorldKind::Tie) {
                ++out.visible;
                tie_detail(i, d, lod, put);
                continue;
            }
            // a shrub: whole up to kFade before its distance, then fading; with a stand-in, replaced by it past far_switch
            const float out_fade = std::min((limit - e.z) / kFade, 1.0f);
            float near_alpha = out_fade, far_alpha = 0.0f;
            if (c.has_far && view.draw_distance > 0.0f) {  // (no limit: no stand-ins)
                const float past = d - in.far_switch * view.draw_distance;
                if (in.far_switch <= 0.0f || past >= kFade) {
                    near_alpha = 0.0f;
                    far_alpha = std::min((limit - e.z) / (2.0f * kFade), 1.0f);
                } else {
                    near_alpha = past <= 0.0f ? 1.0f : 1.0f - past / kFade;
                    far_alpha = past <= 0.0f ? 0.0f : past / kFade;
                }
            }
            if (near_alpha <= 0.0f && far_alpha <= 0.0f) continue;
            ++out.visible;
            if (near_alpha > 0.0f) put(Part::Detail0, {i, 0.0f, near_alpha});
            if (far_alpha > 0.0f) put(Part::Far, {i, 0.0f, far_alpha});
        }

        for (std::size_t k = 0; k < kLists + kWorldSteps; ++k) {
            if (lists[k].empty()) continue;
            const bool fades = k >= 4 && k < kLists;
            std::vector<Item>& items = fades ? faded_items : out.items;
            const Part part = k < kLists ? static_cast<Part>(k & 3) : Part::Detail0;
            Group g{ci, part, fades, static_cast<std::uint32_t>(items.size()), static_cast<std::uint32_t>(lists[k].size()), morphs[k], static_cast<std::uint8_t>(k < kLists ? 0 : k - kLists + 1)};
            items.insert(items.end(), lists[k].begin(), lists[k].end());
            (fades ? faded : out.groups).push_back(g);
        }
    }
    const auto base = static_cast<std::uint32_t>(out.items.size());
    out.items.insert(out.items.end(), faded_items.begin(), faded_items.end());
    for (Group g : faded) {
        g.first += base;
        out.groups.push_back(g);
    }
}

void cull_casters(const WorldLevel& level, const View& view, const CastView& map, DrawList& out) {
    static thread_local std::vector<Item> lists[3];
    out.items.clear();
    out.groups.clear();
    out.covering.clear();
    out.covering_chunks.clear();
    out.tested = out.visible = 0;
    const Frustum f(view);
    for (std::uint32_t ci = 0; ci < level.classes.size(); ++ci) {
        const WorldClass& c = level.classes[ci];
        if (c.hidden) continue;
        for (auto& l : lists) l.clear();
        bool morphs[3] = {};
        const auto put = [&morphs](Part p, const Item& it) {
            morphs[static_cast<std::size_t>(p)] |= it.morph > 0.0f;
            lists[static_cast<std::size_t>(p)].push_back(it);
        };
        const float lod[3] = {scaled(c.lod[0], view.lod_distance), scaled(c.lod[1], view.lod_distance), scaled(c.lod[2], view.lod_distance)};
        for (std::uint32_t i = c.first_instance; i < c.first_instance + c.instance_count; ++i) {
            const WorldInstance& in = level.instances[i];
            ++out.tested;
            if (in.zone_groups == 0 || !casts(map, in.bounds)) continue;
            ++out.visible;
            if (c.kind == WorldKind::Shrub) {
                put(Part::Detail0, {i, 0.0f, 1.0f});
                continue;
            }
            const Vec3 e = f.to_view(in.bounds.centre);
            const float away = std::sqrt(dot(e, e)), r = in.bounds.radius;
            if (c.kind == WorldKind::Terrain) {
                const Frustum::Where w = f.sphere(e, r);  // (as the view draws it, or its own shadow would fall on it)
                const bool clipped = w == Frustum::Across && f.box_clipped(level.boxes[c.first_box + (i - c.first_instance)]);
                chunk_detail(i, in.far_switch != 0.0f, clipped, away - r, away + r, lod, put);
                continue;
            }
            const bool zone = view.zones.empty() || (in.zone < view.zones.size() && (view.zones[in.zone] & in.zone_groups) != 0);
            const bool drawn = zone && e.z <= scaled(std::min(in.distance, c.max_distance), view.draw_distance) && f.sphere(e, r) != Frustum::Outside;
            tie_detail(i, drawn ? std::max(0.0f, e.z) : std::max({0.0f, e.z, away - r}), lod, put);
        }
        for (std::size_t k = 0; k < 3; ++k) {
            if (lists[k].empty()) continue;
            out.groups.push_back({ci, static_cast<Part>(k), false, static_cast<std::uint32_t>(out.items.size()), static_cast<std::uint32_t>(lists[k].size()), morphs[k]});
            out.items.insert(out.items.end(), lists[k].begin(), lists[k].end());
        }
    }
}

ListDiff compare(const DrawList& want, const DrawList& got) {
    struct Key {
        std::uint32_t instance;
        Part part;
        Item item;
    };
    const auto keys = [](const DrawList& l) {
        std::vector<Key> k;
        k.reserve(l.items.size());
        for (const Group& g : l.groups)
            for (std::uint32_t i = g.first; i < g.first + g.count; ++i) k.push_back({l.items[i].instance, g.part, l.items[i]});
        std::sort(k.begin(), k.end(), [](const Key& a, const Key& b) { return a.instance != b.instance ? a.instance < b.instance : a.part < b.part; });
        return k;
    };
    const std::vector<Key> a = keys(want), b = keys(got);
    ListDiff d;
    std::size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        if (j == b.size() || (i < a.size() && a[i].instance < b[j].instance)) {
            ++d.missing, ++i;
        } else if (i == a.size() || b[j].instance < a[i].instance) {
            ++d.extra, ++j;
        } else if (a[i].part == b[j].part) {
            ++d.same;
            d.max_morph = std::max(d.max_morph, std::fabs(a[i].item.morph - b[j].item.morph));
            d.max_alpha = std::max(d.max_alpha, std::fabs(a[i].item.alpha - b[j].item.alpha));
            ++i, ++j;
        } else {
            ++d.other_detail;
            (a[i].part < b[j].part ? i : j)++;
        }
    }
    return d;
}

}  // namespace rac::scene

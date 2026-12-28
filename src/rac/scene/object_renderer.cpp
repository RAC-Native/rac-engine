// rac/scene/object_renderer.cpp: see object_renderer.h.
#include <rac/scene/cast.h>
#include <rac/scene/light.h>
#include <rac/scene/object_renderer.h>
#include <rac/scene/view_push.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>

namespace rac::scene {
namespace {

struct Seen {  // object.vert's
    std::uint32_t object;
    float clear;
};
struct Record {  // object.vert's Object
    Placement place;
    float to_light[9], light[9];
    Vec3 ambient;
    float wrap[3];
    std::uint32_t first_joint, last_joint;
    std::uint32_t tint;
    float opacity;
};
static_assert(sizeof(Record) == 160);

constexpr float kNoLimit = 3.0e38f;
float scaled(float distance, float scale) { return scale > 0.0f ? std::min(distance * scale, kNoLimit) : kNoLimit; }
float depth_of(const View& v, const Vec3& p) {
    return (p.x - v.eye.x) * v.forward.x + (p.y - v.eye.y) * v.forward.y + (p.z - v.eye.z) * v.forward.z;
}

}  // namespace

void cull_objects(std::span<const Object> objects, const View& view, ObjectList& out, MixedOrder order) {
    struct Kept {
        std::uint32_t object, model;
        std::uint8_t part;
        bool mixed;
        float depth;
    };
    static thread_local std::vector<Kept> kept;
    kept.clear();
    out.items.clear();
    out.groups.clear();
    out.tested = static_cast<std::uint32_t>(objects.size());
    const float kx = std::sqrt(1.0f + view.tan_x * view.tan_x), ky = std::sqrt(1.0f + view.tan_y * view.tan_y);
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const Object& o = objects[i];
        if ((o.views >> static_cast<unsigned>(view.id) & 1) == 0 || o.opacity <= 0.0f || cut_away(view, o.bounds)) continue;
        const Vec3 d{o.bounds.centre.x - view.eye.x, o.bounds.centre.y - view.eye.y, o.bounds.centre.z - view.eye.z};
        const auto along = [&](const Vec3& a) { return d.x * a.x + d.y * a.y + d.z * a.z; };
        const float z = along(view.forward), r = o.bounds.radius;
        if (z + r <= view.near_z || z - r > scaled(o.distance, view.draw_distance)) continue;
        if (view.tan_x * z - std::fabs(along(view.right)) < -kx * r || view.tan_y * z - std::fabs(along(view.up)) < -ky * r) continue;
        const bool far = z > scaled(o.far_model, view.lod_distance);
        kept.push_back({static_cast<std::uint32_t>(i), o.model, static_cast<std::uint8_t>(far), (o.flags & (kObjectTranslucent | kObjectInOrder)) != 0 || o.opacity < 1.0f, z});
    }
    // (the order is a whole one, so that the same objects give the same list)
    std::sort(kept.begin(), kept.end(), [order](const Kept& a, const Kept& b) {
        if (a.mixed != b.mixed) return b.mixed;
        if (a.mixed) return order == MixedOrder::FarToNear && a.depth != b.depth ? a.depth > b.depth : a.object < b.object;
        if (a.model != b.model) return a.model < b.model;
        if (a.part != b.part) return a.part < b.part;
        return a.depth != b.depth ? a.depth < b.depth : a.object < b.object;
    });
    for (const Kept& k : kept) {
        const auto at = static_cast<std::uint32_t>(out.items.size());
        if (out.groups.empty() || k.mixed || out.groups.back().model != k.model || out.groups.back().part != k.part) out.groups.push_back({k.model, k.part, k.mixed, at, 0});
        ++out.groups.back().count;
        out.items.push_back(k.object);
    }
}

void cull_casters(std::span<const Object> objects, const View& view, const CastView& map, ObjectList& out) {
    struct Kept {
        std::uint32_t object, model;
        std::uint8_t part;
    };
    static thread_local std::vector<Kept> kept;
    kept.clear();
    out.items.clear();
    out.groups.clear();
    out.tested = static_cast<std::uint32_t>(objects.size());
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const Object& o = objects[i];
        if (o.opacity <= 0.0f || (o.flags & kObjectHidesNothing) != 0 || !casts(map, o.bounds)) continue;
        const bool far = depth_of(view, o.bounds.centre) > scaled(o.far_model, view.lod_distance);
        kept.push_back({static_cast<std::uint32_t>(i), o.model, static_cast<std::uint8_t>(far)});
    }
    std::sort(kept.begin(), kept.end(), [](const Kept& a, const Kept& b) {
        return a.model != b.model ? a.model < b.model : a.part != b.part ? a.part < b.part : a.object < b.object;
    });
    for (const Kept& k : kept) {
        if (out.groups.empty() || out.groups.back().model != k.model || out.groups.back().part != k.part)
            out.groups.push_back({k.model, k.part, false, static_cast<std::uint32_t>(out.items.size()), 0});
        ++out.groups.back().count;
        out.items.push_back(k.object);
    }
}

struct ObjectRenderer::Impl {
    gpu::Device& dev;
    gpu::ShaderId world, vert;
    gpu::Buffer *vertices = nullptr, *indices = nullptr;
    struct Slot {
        gpu::Buffer *objects = nullptr, *joints = nullptr, *seen = nullptr;
        std::vector<gpu::Buffer*> old;  // outgrown this frame: the draws already recorded still read them
    };
    std::vector<Slot> slot;
    int now = 0;
    std::size_t used = 0;
    std::span<const Object> objects;
    std::vector<Range> ranges;
    std::vector<Mesh> models;
    std::vector<Texture> textures;
    SunLight sun;
    gpu::ShaderId lit = 0, cut = 0;
    const gpu::Image* cascades = nullptr;
    std::vector<PointLight> points;
    std::vector<Glow> glows;
    FrameData memory;  // (the views' point lights, the glows)
    float cutout = 0;
    Stats stats;

    Impl(gpu::Device& d, gpu::ShaderId w, gpu::ShaderId v, int n) : dev(d), world(w), vert(v), slot(static_cast<std::size_t>(n)), memory(d, n) {}
    void drop(gpu::Buffer*& b) {
        if (b != nullptr) dev.destroy(b);
        b = nullptr;
    }
    void drop_old(Slot& s) {
        for (gpu::Buffer*& b : s.old) drop(b);
        s.old.clear();
    }
    // Room for `bytes` in a slot's buffer; its contents are not kept
    bool fit(Slot& s, gpu::Buffer*& b, std::size_t bytes) {
        if (b != nullptr && bytes <= b->size) return true;
        gpu::Buffer* n = dev.make_buffer(gpu::BufferKind::Storage, std::max<std::size_t>({bytes, 16384, b != nullptr ? 2 * static_cast<std::size_t>(b->size) : 0}));
        if (n == nullptr) return false;
        if (b != nullptr) s.old.push_back(b);
        b = n;
        return true;
    }
    // Room for `n` more of what is seen this frame
    bool room(Slot& s, std::size_t n) {
        if (s.seen != nullptr && (used + n) * sizeof(Seen) <= s.seen->size) return true;
        // (a new buffer, always larger: what this frame's other views wrote stays in the old one)
        if (!fit(s, s.seen, std::max<std::size_t>(n * sizeof(Seen), s.seen != nullptr ? s.seen->size + 1 : 0))) return false;
        used = 0;
        return true;
    }
};

ObjectRenderer::ObjectRenderer(gpu::Device& device, gpu::ShaderId world, gpu::ShaderId vert, int slots) : p_(std::make_unique<Impl>(device, world, vert, slots)) {}
ObjectRenderer::~ObjectRenderer() {
    Impl& r = *p_;
    r.dev.wait_idle();
    r.drop(r.vertices), r.drop(r.indices);
    for (Impl::Slot& s : r.slot) r.drop(s.objects), r.drop(s.joints), r.drop(s.seen), r.drop_old(s);
}
const ObjectRenderer::Stats& ObjectRenderer::stats() const { return p_->stats; }

bool ObjectRenderer::load(const ObjectMeshes& m, std::string& error) {
    Impl& r = *p_;
    r.dev.wait_idle();
    r.drop(r.vertices), r.drop(r.indices);
    r.objects = {};
    r.ranges.assign(m.ranges.begin(), m.ranges.end());
    r.models.assign(m.models.begin(), m.models.end());
    r.textures.assign(m.textures.begin(), m.textures.end());
    r.cutout = m.cutout;
    const auto make = [&](gpu::BufferKind kind, const void* data, std::size_t bytes) {
        gpu::Buffer* b = r.dev.make_buffer(kind, std::max<std::size_t>(bytes, 16));
        if (b != nullptr && bytes != 0) std::memcpy(b->ptr, data, bytes);
        return b;
    };
    r.vertices = make(gpu::BufferKind::Storage, m.vertices.data(), m.vertices.size_bytes());
    r.indices = make(gpu::BufferKind::Index, m.indices.data(), m.indices.size_bytes());
    if (r.vertices != nullptr && r.indices != nullptr) return true;
    r.drop(r.vertices), r.drop(r.indices);
    error = "no memory for the models";
    return false;
}

bool ObjectRenderer::begin_frame(int slot, std::span<const Object> objects, std::span<const Placement> joints) {
    Impl& r = *p_;
    r.now = slot;
    r.used = 0;
    r.stats = {};
    r.objects = {};
    r.sun = {};
    r.memory.begin(slot);
    Impl::Slot& s = r.slot[static_cast<std::size_t>(slot)];
    r.drop_old(s);
    static_assert(sizeof(Placement) == 48);  // (object.vert's Place)
    if (!r.fit(s, s.objects, objects.size() * sizeof(Record)) || !r.fit(s, s.joints, joints.size_bytes())) return false;
    if (!joints.empty()) std::memcpy(s.joints->ptr, joints.data(), joints.size_bytes());
    Record* out = reinterpret_cast<Record*>(s.objects->ptr);
    for (const Object& o : objects) {
        Record rec{};
        rec.place = o.place;
        for (std::size_t i = 0; i < 3; ++i) {
            std::memcpy(rec.to_light + 3 * i, &o.lights[i].to_light, 12);
            std::memcpy(rec.light + 3 * i, &o.lights[i].colour, 12);
            rec.wrap[i] = o.lights[i].wrap;
        }
        rec.ambient = o.ambient;
        // (joints the frame does not have: drawn unposed sooner than with another's)
        const bool posed = o.joint_count != 0 && std::size_t{o.first_joint} + o.joint_count <= joints.size();
        rec.first_joint = posed ? o.first_joint : ~0u;
        rec.last_joint = posed ? o.joint_count - 1u : 0u;
        rec.tint = o.tint, rec.opacity = o.opacity;
        *out++ = rec;  // (one write: the memory may be the card's)
    }
    r.objects = objects;
    return true;
}

void ObjectRenderer::set_light(const SunLight& sun, gpu::ShaderId lit, const gpu::Image* cascades, std::span<const PointLight> points, std::span<const Glow> glows) {
    p_->glows.assign(glows.begin(), glows.end());
    p_->sun = sun, p_->lit = lit, p_->cascades = cascades;
    p_->points.clear();
    for (const bool on : {true, false})  // (those that light their colours first)
        for (const PointLight& l : points)
            if (l.on_objects == on) p_->points.push_back(l);
}

void ObjectRenderer::set_cut(gpu::ShaderId cut) { p_->cut = cut; }

bool ObjectRenderer::draw(const View& view, const ObjectList& list, bool mark) {
    Impl& r = *p_;
    if (view.cut.on && r.cut == 0) return false;
    if (r.vertices == nullptr || r.objects.empty() || list.items.empty()) return true;
    Impl::Slot& s = r.slot[static_cast<std::size_t>(r.now)];
    if (!r.room(s, list.items.size())) return false;
    ViewPush push = view_push(view);
    push.fog_colour[3] = r.cutout;
    const auto base = static_cast<std::uint32_t>(r.used);
    Seen* const out = reinterpret_cast<Seen*>(s.seen->ptr) + base;
    // an object's fog is one, by the depth of its place, as the original's
    for (std::size_t i = 0; i < list.items.size(); ++i) out[i] = {list.items[i], fog_left(push, depth_of(view, r.objects[list.items[i]].place.pos))};
    r.used += list.items.size();

    gpu::Bindings b;
    b.buffers[0] = r.vertices, b.buffers[1] = s.objects, b.buffers[2] = s.joints, b.buffers[3] = s.seen;
    b.push_size = sizeof push;
    std::memcpy(b.push, &push, sizeof push);
    const bool lit = r.sun.on && !view.plain && !view.cut.on;
    const gpu::ShaderId vert = lit ? r.lit + kLitObjectVert : view.cut.on ? r.cut + kCutObjectVert : r.vert;
    const std::uint8_t back = back_of(view);
    LightData light = light_data(r.sun, view);
    std::uint32_t glows = 0;
    if (lit) bind_points(b, light, r.memory, r.points, view, true), glows = bind_glows(b, r.memory, r.glows), bind_light(b, light, r.cascades);
    const auto glow_of = [&](const Texture& t) {  // (pushed with a draw's texture)
        if (glows == 0) return;
        const float g[2] = {static_cast<float>(t.first_glow), static_cast<float>(glows)};
        std::memcpy(b.push + offsetof(ViewPush, glow), g, sizeof g);
    };
    // what covers, then the cutouts, then what mixes: the opaque objects' parts first, then the mixed objects whole
    for (int pass = 0; pass < 4; ++pass)
        for (const ObjectGroup& g : list.groups) {
            if (g.mixed != (pass == 3) || g.model >= r.models.size()) continue;
            const Mesh& m = r.models[g.model];
            const Object& first = r.objects[list.items[g.first]];
            const bool hides = !g.mixed || (first.flags & kObjectHidesNothing) == 0;
            const bool in_order = g.mixed && hides && (first.flags & kObjectInOrder) != 0 && first.opacity >= 1.0f;
            const Mesh::Span& part = m.part[g.part != 0 && m.part[1].count != 0 ? 1 : 0];
            if (g.mixed && hides && first.opacity < 1.0f) {
                // a fading object is one layer: its depth first, so that only what is nearest of it is mixed, whatever the order it is in
                const auto covers_from = [&](float a) { std::memcpy(b.push + offsetof(ViewPush, fog_colour) + 3 * sizeof(float), &a, sizeof a); };
                covers_from(first.covers_from);
                for (std::uint32_t n = part.first; n < part.first + part.count; ++n) {
                    const Range& a = r.ranges[n];
                    if (a.surface == Surface::Blend) continue;
                    gpu::PipeKey key;
                    key.vs = vert;  // (the same, or the depths would not be)
                    key.fs = lit ? r.lit + kLitObjectCutoutFrag : r.world + kWorldCutoutFrag;
                    key.depth_test = depth_test_of(view), key.depth_write = 1;
                    key.cull = a.two_sided ? 0 : back;
                    key.write_mask = 0;
                    b.texture = r.textures[a.texture].image;
                    b.sampler = r.textures[a.texture].sampler;
                    if (r.dev.draw_instanced(key, b, r.indices, a.first_index, a.index_count, a.vertex_base, base + g.first, g.count)) ++r.stats.draws;
                    else ++r.stats.not_drawn;
                }
                covers_from(r.cutout);
            }
            for (std::uint32_t n = 0; n < part.count * (in_order ? 2 : 1); ++n) {
                const Range& a = r.ranges[part.first + (in_order ? n / 2 : n)];
                const bool cutout = a.surface == Surface::Cutout, blend = a.surface == Surface::Blend;
                if (in_order && n % 2 != 0 && !cutout) continue;  // (a cutout's are two draws: what covers, then what mixes)
                if (!g.mixed && !(blend ? pass == 2 : cutout ? pass >= 1 : pass == 0)) continue;
                const bool fringe = cutout && (in_order ? n % 2 != 0 : pass == 2);
                gpu::PipeKey key;
                const bool covers = cutout && (!g.mixed || in_order);
                key.vs = vert;
                key.fs = lit ? r.lit + (fringe ? kLitObjectFringeFrag : covers ? kLitObjectCutoutFrag : kLitObjectFrag)
                             : r.world + (fringe ? kWorldFringeFrag : covers ? kWorldCutoutFrag : kWorldFrag);
                key.depth_test = depth_test_of(view);
                // (a mixed object hides its own far side, as the original's: only what its textures let through does not cover)
                key.depth_write = hides && !blend && !fringe && !(g.mixed && cutout && !in_order);
                if (view.preserve_alpha) key.write_mask = 0x7;
                key.cull = a.two_sided ? 0 : back;
                if (mark) key.stencil = gpu::kStencilMark;
                if (pass != 0) mix_by_alpha(key, view);
                b.texture = r.textures[a.texture].image;
                b.sampler = r.textures[a.texture].sampler;
                glow_of(r.textures[a.texture]);
                if (!r.dev.draw_instanced(key, b, r.indices, a.first_index, a.index_count, a.vertex_base, base + g.first, g.count)) {
                    ++r.stats.not_drawn;
                    continue;
                }
                ++r.stats.draws;
                r.stats.instances += g.count;
                r.stats.triangles += std::uint64_t{a.index_count} / 3 * g.count;
            }
        }
    return true;
}

bool ObjectRenderer::cast(const CastView& map, const View& view, const ObjectList& list, gpu::ShaderId cast) {
    Impl& r = *p_;
    if (r.vertices == nullptr || r.objects.empty() || list.items.empty()) return true;
    Impl::Slot& s = r.slot[static_cast<std::size_t>(r.now)];
    if (!r.room(s, list.items.size())) return false;
    ViewPush push = cast_push(map, view);
    push.fog_colour[3] = r.cutout;
    const auto base = static_cast<std::uint32_t>(r.used);
    Seen* const out = reinterpret_cast<Seen*>(s.seen->ptr) + base;
    for (std::size_t i = 0; i < list.items.size(); ++i) out[i] = {list.items[i], 1.0f};
    r.used += list.items.size();

    gpu::Bindings b;
    b.buffers[0] = r.vertices, b.buffers[1] = s.objects, b.buffers[2] = s.joints, b.buffers[3] = s.seen;
    b.push_size = sizeof push;
    std::memcpy(b.push, &push, sizeof push);
    for (const bool cutouts : {false, true})
        for (const ObjectGroup& g : list.groups) {
            if (g.model >= r.models.size()) continue;
            const Mesh& m = r.models[g.model];
            const Mesh::Span& part = m.part[g.part != 0 && m.part[1].count != 0 ? 1 : 0];
            for (std::uint32_t k = part.first; k < part.first + part.count; ++k) {
                const Range& a = r.ranges[k];
                if (a.surface == Surface::Blend || (a.surface == Surface::Cutout) != cutouts) continue;
                gpu::PipeKey key;
                key.vs = r.vert, key.fs = cast + (cutouts ? kCastCutoutFrag : kCastFrag);
                key.depth_test = 3 + 1, key.depth_write = 1;  // (VkCompareOp + 1: as near or nearer)
                key.write_mask = 0, key.bias = 1;
                b.texture = r.textures[a.texture].image;
                b.sampler = r.textures[a.texture].sampler;
                if (!r.dev.draw_instanced(key, b, r.indices, a.first_index, a.index_count, a.vertex_base, base + g.first, g.count)) {
                    ++r.stats.not_drawn;
                    continue;
                }
                ++r.stats.draws;
                r.stats.instances += g.count;
                r.stats.triangles += std::uint64_t{a.index_count} / 3 * g.count;
            }
        }
    return true;
}

}  // namespace rac::scene

// rac/scene/world_renderer.cpp: see world_renderer.h.
#include <rac/scene/world_renderer.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace rac::scene {
namespace {

struct Seen {  // world.vert's
    std::uint32_t instance, colours;
    float morph;
    std::uint32_t alpha_clear;
};
struct Push {
    float clip[16];
    float fog[4];
    float fog_colour[4];
    float bands[4];
};
static_assert(sizeof(Push) <= gpu::kPushBytes);

// World to clip, column by column: x and y over the tangents (y down), z the near plane (reversed, infinite), w the depth
void clip_of(const View& v, float m[16]) {
    const auto row = [&](const Vec3& a, float k, float add, int r) {
        m[r] = a.x * k, m[4 + r] = a.y * k, m[8 + r] = a.z * k;
        m[12 + r] = -(a.x * v.eye.x + a.y * v.eye.y + a.z * v.eye.z) * k + add;
    };
    row(v.right, 1.0f / v.tan_x, 0.0f, 0);
    row(v.up, -1.0f / v.tan_y, 0.0f, 1);
    row({0, 0, 0}, 1.0f, v.near_z, 2);
    row(v.forward, 1.0f, 0.0f, 3);
}

std::uint32_t unorm16(float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 65535.0f + 0.5f); }

constexpr std::uint8_t kGreaterOrEqual = 6 + 1;                       // VkCompareOp + 1
constexpr std::uint8_t kSrcAlpha = 6, kOneMinusSrcAlpha = 7;          // VkBlendFactor

}  // namespace

struct WorldRenderer::Impl {
    gpu::Device& dev;
    gpu::ShaderId first;
    int slots;
    gpu::Buffer *vertices = nullptr, *terrain = nullptr, *indices = nullptr, *places = nullptr, *stand_ins = nullptr;
    struct Slot {
        gpu::Buffer *colours = nullptr, *seen = nullptr;
        std::vector<gpu::Buffer*> old;  // outgrown this frame: the draws already recorded still read them
        std::vector<std::pair<std::uint32_t, std::uint32_t>> stale;  // the colours this slot's copy lacks
    };
    std::vector<Slot> slot;
    int now = 0;
    std::size_t used = 0;
    std::vector<std::uint32_t> colours;
    WorldLevel level;
    std::vector<Range> ranges;
    std::vector<Mesh> meshes;
    std::vector<Texture> textures;
    float cutout = 0;
    Stats stats;

    Impl(gpu::Device& d, gpu::ShaderId f, int n) : dev(d), first(f), slots(n), slot(static_cast<std::size_t>(n)) {}
    void drop(gpu::Buffer*& b) {
        if (b != nullptr) dev.destroy(b);
        b = nullptr;
    }
    void clear() {
        dev.wait_idle();
        drop(vertices), drop(terrain), drop(indices), drop(places), drop(stand_ins);
        for (Slot& s : slot) {
            drop(s.colours), drop(s.seen);
            for (gpu::Buffer*& b : s.old) drop(b);
            s.old.clear();
            s.stale.clear();
        }
    }
    template <class T>
    gpu::Buffer* make(gpu::BufferKind kind, std::span<const T> data) {
        gpu::Buffer* b = dev.make_buffer(kind, std::max<std::size_t>(data.size_bytes(), 16));
        if (b != nullptr && !data.empty()) std::memcpy(b->ptr, data.data(), data.size_bytes());
        return b;
    }
    // Room for `n` more in the slot's list; what the frame already wrote stays where its draws read it
    bool room(std::size_t n) {
        Slot& s = slot[static_cast<std::size_t>(now)];
        if (s.seen != nullptr && (used + n) * sizeof(Seen) <= s.seen->size) return true;
        const std::size_t want = std::max<std::size_t>(std::max<std::size_t>(n, 4096), s.seen != nullptr ? 2 * s.seen->size / sizeof(Seen) : 0);
        gpu::Buffer* b = dev.make_buffer(gpu::BufferKind::Storage, want * sizeof(Seen));
        if (b == nullptr) return false;
        if (s.seen != nullptr) s.old.push_back(s.seen);
        s.seen = b;
        used = 0;
        return true;
    }
};

WorldRenderer::WorldRenderer(gpu::Device& device, gpu::ShaderId first, int slots) : p_(std::make_unique<Impl>(device, first, slots)) {}
WorldRenderer::~WorldRenderer() { p_->clear(); }
const WorldRenderer::Stats& WorldRenderer::stats() const { return p_->stats; }

bool WorldRenderer::load(const WorldLevel& level, const WorldMeshes& m, std::string& error) {
    Impl& r = *p_;
    r.clear();
    r.level = level;
    r.colours.assign(m.colours.begin(), m.colours.end());
    r.ranges.assign(m.ranges.begin(), m.ranges.end());
    r.meshes.assign(m.meshes.begin(), m.meshes.end());
    r.textures.assign(m.textures.begin(), m.textures.end());
    r.vertices = r.make(gpu::BufferKind::Storage, m.vertices);
    r.terrain = r.make(gpu::BufferKind::Storage, m.terrain);
    r.indices = r.make(gpu::BufferKind::Index, m.indices);
    static_assert(sizeof(Placement) == 48);  // (world.vert's Place)
    r.places = r.make(gpu::BufferKind::Storage, level.placements);
    static_assert(sizeof(StandIn) == 16);  // (world.vert's)
    std::vector<StandIn> pictures(m.stand_ins.begin(), m.stand_ins.end());
    if (!pictures.empty()) pictures.resize(level.instances.size());
    r.stand_ins = r.make(gpu::BufferKind::Storage, std::span<const StandIn>(pictures));
    r.cutout = m.cutout;
    bool ok = r.stand_ins != nullptr && r.vertices != nullptr && r.terrain != nullptr && r.indices != nullptr && r.places != nullptr;
    for (Impl::Slot& s : r.slot) {
        s.colours = r.make(gpu::BufferKind::Storage, std::span<const std::uint32_t>(r.colours));
        ok &= s.colours != nullptr;
    }
    if (!ok) {
        r.clear();
        error = "no memory for the level's buffers";
    }
    return ok;
}

void WorldRenderer::begin_frame(int slot, std::span<const Relit> relit) {
    Impl& r = *p_;
    r.now = slot;
    r.used = 0;
    r.stats = {};
    for (const Relit& c : relit) {
        if (c.first >= r.colours.size()) continue;
        const std::size_t n = std::min(c.rgba.size(), r.colours.size() - c.first);
        std::copy_n(c.rgba.begin(), n, r.colours.begin() + c.first);
        for (Impl::Slot& s : r.slot) s.stale.emplace_back(c.first, static_cast<std::uint32_t>(n));
    }
    Impl::Slot& s = r.slot[static_cast<std::size_t>(slot)];
    for (gpu::Buffer*& b : s.old) r.drop(b);
    s.old.clear();
    if (s.colours != nullptr)
        for (const auto& [at, n] : s.stale) std::memcpy(s.colours->ptr + std::size_t{4} * at, r.colours.data() + at, std::size_t{4} * n);
    s.stale.clear();
}

bool WorldRenderer::draw(const View& view, const DrawList& list) {
    Impl& r = *p_;
    if (r.vertices == nullptr || list.items.empty()) return true;
    if (!r.room(list.items.size())) return false;
    Impl::Slot& s = r.slot[static_cast<std::size_t>(r.now)];
    const std::size_t base = r.used;
    Seen* const out = reinterpret_cast<Seen*>(s.seen->ptr) + base;
    Push push{};
    clip_of(view, push.clip);
    push.fog[0] = view.fog_near;
    push.fog[1] = view.fog_far > view.fog_near ? 1.0f / (view.fog_far - view.fog_near) : 0.0f;
    push.fog[2] = view.fog_near_clear, push.fog[3] = view.fog_far_clear;
    push.fog_colour[0] = view.fog_colour.x, push.fog_colour[1] = view.fog_colour.y, push.fog_colour[2] = view.fog_colour.z;
    push.fog_colour[3] = r.cutout;

    // a thing's fog is one, by the depth of its middle (a shrub's: of its place), as the original's; the terrain's is by vertex
    for (const Group& g : list.groups) {
        const WorldKind kind = r.level.classes[g.cls].kind;
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i) {
            const Item& it = list.items[i];
            const WorldInstance& in = r.level.instances[it.instance];
            const Vec3& at = kind == WorldKind::Shrub ? r.level.placements[it.instance].pos : in.bounds.centre;
            const float z = (at.x - view.eye.x) * view.forward.x + (at.y - view.eye.y) * view.forward.y + (at.z - view.eye.z) * view.forward.z;
            const float left = std::lerp(view.fog_near_clear, view.fog_far_clear, std::clamp((std::max(z, 0.0f) - push.fog[0]) * push.fog[1], 0.0f, 1.0f));
            out[i] = {it.instance, in.colours, it.morph, unorm16(it.alpha) | unorm16(left) << 16};
        }
    }
    r.used += list.items.size();

    gpu::Bindings b;
    b.buffers[1] = r.places, b.buffers[2] = s.colours, b.buffers[3] = s.seen, b.buffers[4] = r.stand_ins;
    b.push_size = sizeof push;

    const auto draw = [&](const Group& g, const Range& a, std::uint32_t first, std::uint32_t count, int pass) {
        const bool mixed = g.faded || a.surface == Surface::Blend, fringe = !mixed && pass == 2;
        const bool blend = mixed || a.surface == Surface::Cutout;
        gpu::PipeKey k;
        k.vs = r.first + (r.level.classes[g.cls].kind == WorldKind::Terrain ? kTerrainVert : g.part == Part::Far ? kStandInVert : kWorldVert);
        k.fs = r.first + (mixed || a.surface == Surface::Opaque ? kWorldFrag : fringe ? kWorldFringeFrag : kWorldCutoutFrag);
        k.depth_test = kGreaterOrEqual;
        k.depth_write = !mixed && !fringe;
        k.cull = a.two_sided ? 0 : 1;
        if (blend) k.blend = 1, k.src = kSrcAlpha, k.dst = kOneMinusSrcAlpha, k.src_a = 0, k.dst_a = 1;
        const Texture& t = r.textures[a.texture];
        b.texture = t.image;
        b.sampler = t.sampler;
        if (!r.dev.draw_instanced(k, b, r.indices, a.first_index, a.index_count, a.vertex_base, static_cast<std::uint32_t>(base) + first, count)) {
            ++r.stats.not_drawn;
            return;
        }
        ++r.stats.draws;
        r.stats.instances += count;
        r.stats.triangles += std::uint64_t{a.index_count} / 3 * count;
    };
    // what covers first (the opaque ones, then the cutouts), then what mixes (the cutouts' other pixels too)
    for (int pass = 0; pass < 3; ++pass)
        for (const Group& g : list.groups) {
            const WorldClass& c = r.level.classes[g.cls];
            const bool terrain = c.kind == WorldKind::Terrain;
            const auto part = static_cast<std::size_t>(g.part);
            b.buffers[0] = terrain ? r.terrain : r.vertices;
            for (int d = 0; terrain && d < 2; ++d) {
                const float from = c.lod[d] * view.lod_distance, to = c.lod[d + 1] * view.lod_distance;
                push.bands[2 * d] = from;
                push.bands[2 * d + 1] = to > from ? 1.0f / (to - from) : 0.0f;
            }
            if (g.part == Part::Far) push.bands[0] = view.eye.x, push.bands[1] = view.eye.y, push.bands[2] = view.eye.z;
            std::memcpy(b.push, &push, sizeof push);
            const std::uint32_t runs = terrain ? g.count : 1, each = terrain ? 1 : g.count;
            for (std::uint32_t i = 0; i < runs; ++i) {
                const std::uint32_t mesh = c.mesh + (terrain ? list.items[g.first + i].instance - c.first_instance : 0);
                const Mesh::Span& m = r.meshes[mesh].part[part];
                for (std::uint32_t k = m.first; k < m.first + m.count; ++k) {
                    const Range& a = r.ranges[k];
                    const bool mixed = g.faded || a.surface == Surface::Blend, cutout = a.surface == Surface::Cutout;
                    if (mixed ? pass == 2 : cutout ? pass >= 1 : pass == 0) draw(g, a, g.first + i, each, pass);
                }
            }
        }
    return true;
}

}  // namespace rac::scene

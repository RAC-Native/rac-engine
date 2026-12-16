#include <rac/level/gc_sea.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace rac::level {

using scene::SurfaceBatch;
using scene::SurfaceVertex;
using scene::Vec3;
using scene::View;

namespace {

template <class T>
T get(std::span<const std::uint8_t> memory, std::size_t at) {
    T v{};
    if (at + sizeof v <= memory.size()) std::memcpy(&v, &memory[at], sizeof v);
    return v;
}

constexpr std::uint32_t kFirstTexture = 100;  // (the sea's numbers count from here in the effects' textures)

// The original's rows: 50 a unit apart, in which the short waves die out; 50 two units apart, in which the long ones do; 5 of 200, flat
constexpr float kShort = 50, kLong = 150, kEnd = 1150;
constexpr int kColumns = 80;

// The part of the water the view sees, as a fan: rows across the way it looks, as wide as they need to be
struct Fan {
    float ax = 0, ay = 1;     // the way ahead on the water
    float from = 0, to = 0;   // how far the first row and the last are
    float wide = 0, wider = 0;  // half of each
    bool any = false;
};
Fan fan_of(const View& v, float over) {
    Fan f;
    const float flat = std::hypot(v.forward.x, v.forward.y);
    if (flat > 1e-4f)
        f.ax = v.forward.x / flat, f.ay = v.forward.y / flat;
    else if (const float up = std::hypot(v.up.x, v.up.y); up > 0)  // (straight down or up: ahead is the picture's top)
        f.ax = v.up.x / up, f.ay = v.up.y / up;
    struct Point {
        float ahead, side;
    };
    Vec3 ray[4];
    constexpr float kCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int i = 0; i < 4; ++i) {
        const float a = kCorner[i][0] * v.tan_x, b = kCorner[i][1] * v.tan_y;
        ray[i] = {v.forward.x + a * v.right.x + b * v.up.x, v.forward.y + a * v.right.y + b * v.up.y, v.forward.z + a * v.right.z + b * v.up.z};
    }
    const float end = kEnd + 4 * over;  // (from high up the near edge is far)
    std::vector<Point> seen;
    const auto meets = [&](const Vec3& r) { return r.z * end < -over * std::hypot(r.x, r.y); };  // the water, before the sea's end
    const auto add = [&](const Vec3& r) {
        const float t = over / std::max(-r.z, 1e-6f);
        seen.push_back({(r.x * f.ax + r.y * f.ay) * t, std::fabs(r.x * f.ay - r.y * f.ax) * t});
    };
    bool ends = false;  // (as far as the sea goes is in the picture)
    for (int i = 0; i < 4; ++i) {
        Vec3 p = ray[i], q = ray[(i + 1) % 4];
        if (meets(p)) add(p);
        if (meets(p) == meets(q)) continue;
        if (meets(q)) std::swap(p, q);
        for (int k = 0; k < 24; ++k) {  // where the sea ends on this side of the picture
            const Vec3 m{0.5f * (p.x + q.x), 0.5f * (p.y + q.y), 0.5f * (p.z + q.z)};
            (meets(m) ? p : q) = m;
        }
        add(p), ends = true;
    }
    if (seen.size() < 2) return f;
    f.from = f.to = seen[0].ahead;
    for (const Point& p : seen) f.from = std::min(f.from, p.ahead), f.to = std::max(f.to, p.ahead);
    if (ends) f.to = std::max(f.to, end);  // (its end is round: farther in the middle)
    f.from -= 2, f.to += 2;  // (the waves move what is at the edge)
    for (const Point& p : seen)
        if (ends)
            f.wider = std::max(f.wider, p.side * f.to / std::max(p.ahead, 0.2f * f.to));  // the sides go on as they are
        else if (p.ahead > f.to - 0.1f * (f.to - f.from))
            f.wider = std::max(f.wider, p.side);
    for (const Point& p : seen) {
        const float near = (f.to - p.ahead) / (f.to - f.from);
        if (near > 0.1f) f.wide = std::max(f.wide, (p.side - f.wider * (1 - near)) / near);
    }
    float short_by = 0;  // (those near the last row were measured as if on it)
    for (const Point& p : seen) short_by = std::max(short_by, p.side - f.wide - (f.wider - f.wide) * (p.ahead - f.from) / (f.to - f.from));
    f.wide += short_by + 2, f.wider += short_by + 2;
    f.any = true;
    return f;
}

std::uint32_t shaded(std::uint32_t rgb, float much) {
    std::uint32_t out = 0;
    for (int i = 0; i < 24; i += 8) out |= static_cast<std::uint32_t>(std::clamp(static_cast<float>(rgb >> i & 255) * much, 0.0f, 255.0f)) << i;
    return out;
}

}  // namespace

Sea read_sea(std::span<const std::uint8_t> memory, const SeaTables& t, const ParticleTextures& textures, std::uint32_t data) {
    Sea s;
    s.height = get<float>(memory, data + 0x4c);
    s.time = static_cast<float>(get<std::int32_t>(memory, t.clock)) / 60.0f;
    for (std::size_t i = 0; i < s.waves.size(); ++i) {
        const std::size_t w = t.waves + 0x1c * i;
        s.waves[i] = {get<float>(memory, w), get<float>(memory, w + 0xc), get<float>(memory, w + 0x10), get<float>(memory, w + 0x14), get<float>(memory, w + 0x18)};
    }
    s.shade = t.shade != 0 ? get<float>(memory, t.shade) : 0;
    const auto layer = [&](std::uint32_t texture, std::uint32_t colour) {
        Sea::Layer l;
        const std::int32_t n = get<std::int32_t>(memory, data + texture);
        const std::uint32_t c = get<std::uint32_t>(memory, data + colour);
        if (n >= 0) l.texture = static_cast<std::int32_t>(textures.effects + kFirstTexture) + n;
        l.rgb = c & 0xffffff, l.opacity = static_cast<float>(c >> 24) / 128.0f;
        return l;
    };
    s.bottom = layer(0, 0x30), s.mirrored = layer(4, 0x34);
    const float size = get<float>(memory, data + 0x24), way = get<float>(memory, data + 0x28) * std::numbers::pi_v<float> / 180, speed = get<float>(memory, data + 0x2c);
    s.size = size > 0 ? size : 1;
    s.moved_x = std::cos(way) * speed * s.time, s.moved_y = std::sin(way) * speed * s.time;
    return s;
}

std::optional<Sea> find_sea(std::span<const std::uint8_t> memory, const SeaTables& t, const ParticleTextures& textures) {
    const std::uint32_t count = t.draw_count != 0 && t.function != 0 ? get<std::uint32_t>(memory, t.draw_count) : 0;
    for (std::uint32_t i = 0; i < count && count <= 64; ++i)
        if (get<std::uint32_t>(memory, t.draws + 4 * i) == t.function)
            return read_sea(memory, t, textures, get<std::uint32_t>(memory, get<std::uint32_t>(memory, t.draw_mobys + 4 * i) + 0x68));
    return std::nullopt;
}

void make_sea(const Sea& sea, const View& view, std::vector<SurfaceVertex>& vertices, std::vector<SurfaceBatch>& batches) {
    if (!(view.eye.z > sea.height) || (sea.bottom.opacity <= 0 && sea.mirrored.opacity <= 0)) return;
    const float height = std::min(sea.height, view.eye.z - 0.5f), over = view.eye.z - height;  // (the camera never in a wave)
    const Fan fan = fan_of(view, over);
    if (!fan.any) return;

    std::vector<float> rows;  // how far each is
    for (float at = fan.from; at < fan.to;) {
        rows.push_back(at);
        const float gone = at - fan.from;
        at += gone < kShort ? 1.0f : gone < kLong ? 2.0f : 200.0f;
    }
    rows.push_back(fan.to);

    const std::size_t across = kColumns + 1;
    std::vector<SurfaceVertex> bottom(rows.size() * across), mirrored(bottom.size());
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const float gone = rows[r] - fan.from, half = fan.wide + (fan.wider - fan.wide) * gone / (fan.to - fan.from);
        const float shorter = std::max(0.0f, 1 - gone / kShort), longer = std::clamp((kLong - gone) / (kLong - kShort), 0.0f, 1.0f);
        const float x0 = view.eye.x + fan.ax * rows[r] - fan.ay * half, y0 = view.eye.y + fan.ay * rows[r] + fan.ax * half;  // the row's first
        const float dx = fan.ay * 2 * half / kColumns, dy = -fan.ax * 2 * half / kColumns;
        // a wave turns by the same angle from one vertex of the row to the next
        struct Turn {
            float s, c, ds, dc, x, y;
        } turn[8];
        std::size_t count = 0;
        for (std::size_t i = 0; i < sea.waves.size(); ++i) {
            const Sea::Wave& w = sea.waves[i];
            const float much = w.height * (i < 4 ? longer : shorter);
            if (much == 0) continue;
            const float at = std::remainder(w.x * x0 + w.y * y0 + w.speed * sea.time + w.phase, 2 * std::numbers::pi_v<float>), step = w.x * dx + w.y * dy;
            turn[count++] = {much * std::sin(at), much * std::cos(at), std::sin(step), std::cos(step), w.x, w.y};
        }
        for (std::size_t c = 0; c < across; ++c) {
            const float x = x0 + dx * static_cast<float>(c), y = y0 + dy * static_cast<float>(c);
            float up = 0;
            Vec3 n{0, 0, 1};  // (not of length 1)
            for (std::size_t i = 0; i < count; ++i) {
                Turn& w = turn[i];
                up += w.s, n.x -= w.x * w.c, n.y -= w.y * w.c;
                const float s = w.s * w.dc + w.c * w.ds;
                w.c = w.c * w.dc - w.s * w.ds, w.s = s;
            }
            SurfaceVertex v;
            v.at = {x, y, height + up};
            const float z = (v.at.x - view.eye.x) * view.forward.x + (v.at.y - view.eye.y) * view.forward.y + (v.at.z - view.eye.z) * view.forward.z;
            const float way = view.fog_far > view.fog_near ? std::clamp((z - view.fog_near) / (view.fog_far - view.fog_near), 0.0f, 1.0f) : 0.0f;
            v.clear = view.fog_near_clear + (view.fog_far_clear - view.fog_near_clear) * way;
            v.uv[0] = (sea.moved_y - y) / sea.size, v.uv[1] = (x - sea.moved_x) / sea.size;
            v.rgba = shaded(sea.bottom.rgb, 1 + sea.shade * (n.x * fan.ax + n.y * fan.ay)) | 0x80000000u;
            bottom[r * across + c] = v;
            // the way to the eye from the flat water, turned back by the normal; the whole sky in a disc of half a picture
            const Vec3 e{view.eye.x - x, view.eye.y - y, over};
            const float en = e.x * n.x + e.y * n.y + e.z * n.z, nn = n.x * n.x + n.y * n.y + n.z * n.z;
            const Vec3 m{n.x * en - 0.5f * e.x * nn, n.y * en - 0.5f * e.y * nn, n.z * en - 0.5f * e.z * nn};
            const float q = 2 * m.z + std::sqrt(e.x * e.x + e.y * e.y + e.z * e.z) * nn;
            v.uv[0] = m.x / std::max(q, 1e-6f), v.uv[1] = m.y / std::max(q, 1e-6f);
            v.rgba = sea.mirrored.rgb | 0x80000000u;
            mirrored[r * across + c] = v;
        }
    }

    const auto add = [&](const std::vector<SurfaceVertex>& from, const Sea::Layer& layer, bool depth) {
        SurfaceBatch b;
        b.first = static_cast<std::uint32_t>(vertices.size());
        for (std::size_t r = 0; r + 1 < rows.size(); ++r)
            for (std::size_t c = 0; c + 1 < across; ++c) {
                const std::size_t i = r * across + c;
                for (const std::size_t k : {i, i + 1, i + across, i + across, i + 1, i + across + 1}) vertices.push_back(from[k]);
            }
        b.count = static_cast<std::uint32_t>(vertices.size()) - b.first;
        b.texture = layer.texture, b.texture_alpha = false;
        b.mix = layer.opacity >= 1 ? SurfaceBatch::Mix::Solid : SurfaceBatch::Mix::Covers, b.opacity = std::min(layer.opacity, 1.0f);
        b.writes_depth = depth;
        b.fog_colour = view.fog_colour;
        batches.push_back(b);
    };
    if (sea.bottom.opacity > 0 && sea.mirrored.opacity < 1) add(bottom, sea.bottom, true);  // (what is mirrored covers it all otherwise)
    if (sea.mirrored.opacity > 0) add(mirrored, sea.mirrored, sea.mirrored.opacity >= 1 || sea.bottom.opacity <= 0);
}

SeaDrawer::SeaDrawer(gpu::Device& device, gpu::ShaderId first, int slots) : device_(device), renderer_(device, first, slots), staging_(static_cast<std::size_t>(slots)) {}
SeaDrawer::~SeaDrawer() {
    device_.wait_idle();
    for (gpu::Image* i : images_) device_.destroy(i);
    for (auto& s : staging_)
        for (gpu::Buffer* b : s) device_.destroy(b);
}

bool SeaDrawer::begin_frame(int slot, const std::shared_ptr<const ParticleTextures>& textures, const Sea* sea, const View& view, std::string& error,
                            std::span<const SurfaceVertex> more, std::span<const SurfaceBatch> more_batches) {
    std::vector<gpu::Buffer*>& staging = staging_[static_cast<std::size_t>(slot)];
    for (gpu::Buffer* b : staging) device_.destroy(b);
    staging.clear();
    error.clear();
    renderer_.begin_frame(slot);
    if (sea == nullptr && more_batches.empty()) return true;
    if (textures == nullptr || textures == refused_) return false;
    std::vector<std::int32_t> used;
    const auto use = [&](std::int32_t t) {
        if (t >= 0 && std::find(used.begin(), used.end(), t) == used.end()) used.push_back(t);
    };
    if (sea != nullptr) use(sea->bottom.texture), use(sea->mirrored.texture);
    for (const SurfaceBatch& b : more_batches) use(b.texture), use(b.next);
    const auto has = [&](std::int32_t t) { return std::find(used_.begin(), used_.end(), t) != used_.end(); };
    const auto refuse = [&](const char* why) { return refused_ = textures, error = why, false; };
    if (textures != textures_ || !std::all_of(used.begin(), used.end(), has)) {  // the few there are, which repeat
        if (textures == textures_)  // (those of before are kept: what comes and goes is loaded once)
            for (const std::int32_t t : used_) use(t);
        std::vector<gpu::Image*> images;
        std::vector<scene::EffectTexture> in(textures->all.size());
        const char* why = nullptr;
        for (std::size_t i = 0; i < used.size() && why == nullptr; ++i) {
            const std::size_t number = static_cast<std::size_t>(used[i]);
            const ParticleTextures::Image* from = number < textures->all.size() ? &textures->all[number] : nullptr;
            if (from == nullptr || from->px.empty()) {
                why = "a surface's texture is not on the disc";
                break;
            }
            gpu::Image* image = device_.make_image(gpu::ImageKind::Texture, from->w, from->h, 1, 1);
            if (image != nullptr) images.push_back(image);
            gpu::Buffer* bytes = device_.make_buffer(gpu::BufferKind::Staging, from->px.size() * 4);
            if (bytes != nullptr) staging.push_back(bytes);
            if (image == nullptr || bytes == nullptr) {
                why = "no memory for the surfaces' textures";
                break;
            }
            std::memcpy(bytes->ptr, from->px.data(), from->px.size() * 4);
            device_.upload_image(image, 0, 0, bytes, 0);
            device_.sample(image);
            in[number].in.image = image, in[number].in.sampler.linear = in[number].in.sampler.anisotropic = 1;
            in[number].in.sampler.clamp_u = in[number].in.sampler.clamp_v = 0;
        }
        device_.wait_idle();
        for (gpu::Image* i : why == nullptr ? images_ : images) device_.destroy(i);
        if (why != nullptr) return refuse(why);
        images_ = std::move(images);
        textures_ = textures, used_ = std::move(used);
        renderer_.textures(in);
    }
    vertices_.clear(), batches_.clear();
    if (sea != nullptr) make_sea(*sea, view, vertices_, batches_);
    if (!batches_.empty() && renderer_.add(vertices_, batches_) == ~0u) return error = "no memory for the sea", false;
    if (!more_batches.empty() && renderer_.add(more, more_batches) == ~0u) return error = "no memory for the surfaces", false;
    return true;
}

}  // namespace rac::level

#ifdef RAC_TEXTURE_PACKS
#include <rac/texture_packs/packs.h>
#endif
#include <rac/level/gc_particles.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>

namespace rac::level {

using scene::EffectQuad;
using scene::Vec3;

void read_particles(std::span<const std::uint8_t> memory, const ParticleTables& t, const scene::View& view, std::vector<EffectQuad>& out, std::size_t& unknown) {
    out.clear(), unknown = 0;
    const auto word = [&](std::size_t a) { std::uint32_t v = 0; if (a + 4 <= memory.size()) std::memcpy(&v, &memory[a], 4); return v; };
    const auto number = [&](std::size_t a) { float v = 0; if (a + 4 <= memory.size()) std::memcpy(&v, &memory[a], 4); return v; };
    const auto three = [&](std::size_t a) { return Vec3{number(a), number(a + 4), number(a + 8)}; };
    const std::size_t pool = word(t.pool);
    const std::int32_t last = std::min(static_cast<std::int32_t>(word(t.last)), 0xffff);
    const float far_clip = static_cast<float>(static_cast<std::int32_t>(word(t.far))) / 4096.0f;
    if (pool == 0) return;
    std::vector<std::pair<std::int32_t, EffectQuad>> all;  // (how far, in quarters)
    for (std::int32_t i = last; i >= 0; --i) {
        const std::size_t p = pool + 64 * static_cast<std::size_t>(i);
        // +1 its shape (the top bit: no particle), +2 its texture, +3 how it mixes, +4 its colour, +8 its turn, +9 where it is seen,
        // +0xc its size (a line's, a ribbon's second colour), +0x10 where it is, +0x20 its other end
        if (p + 64 > memory.size() || (memory[p + 1] & 0x80) != 0) continue;
        const std::uint32_t shape = memory[p + 1] & 3, range = memory[p + 9];
        EffectQuad q;
        const Vec3 from = three(p + 0x10), to = three(p + 0x20);
        q.at = shape < 2 ? from : Vec3{(from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f, (from.z + to.z) * 0.5f};
        q.fade_near = 0.25f * static_cast<float>(range & 15), q.fade_in = 1;
        q.fade_far = std::min(32.0f * static_cast<float>(range >> 4), far_clip), q.fade_out = 16;
        // (the original lets these through, and its fade past 480 wraps round to whole; its dip just before 480 is left out)
        if (t.far_15 && shape < 2 && (range >> 4) == 15) q.fade_far = far_clip, q.fade_out = 0;
        const Vec3 d{q.at.x - view.eye.x, q.at.y - view.eye.y, q.at.z - view.eye.z};
        const float z = d.x * view.forward.x + d.y * view.forward.y + d.z * view.forward.z;
        if (z <= q.fade_near || z >= q.fade_far) continue;
        for (std::uint32_t& c : q.rgba) c = word(p + 4);
        q.texture = memory[p + 2];
        q.adds = memory[p + 3] == 0x48;
        if (shape != 2 && !q.adds && memory[p + 3] != 0x44) ++unknown;
        const auto wave = [&](std::uint32_t step) { return number(t.sine + 4 * (step & 255)); };
        const float s = wave(memory[p + 8]), c = wave(memory[p + 8] + 192u);
        if (shape == 0) {  // turned to the view; the screen's rows go down, the corners' y up
            const float h = number(p + 0xc) / 210000.0f;
            q.shape = EffectQuad::Shape::Facing, q.ease = 0.5f;
            q.corner[0] = {s * h, -c * h, 0}, q.corner[1] = {-c * h, -s * h, 0}, q.corner[2] = {c * h, s * h, 0}, q.corner[3] = {-s * h, c * h, 0};
        } else if (shape == 1) {  // flat on the ground
            const float h = number(p + 0xc) / 420000.0f;
            q.corner[0] = {s * h, c * h, 0}, q.corner[1] = {-c * h, s * h, 0}, q.corner[2] = {c * h, -s * h, 0}, q.corner[3] = {-s * h, -c * h, 0};
            q.nearest = h + 0.0625f;
        } else {
            q.corner[0] = {from.x - q.at.x, from.y - q.at.y, from.z - q.at.z}, q.corner[1] = {to.x - q.at.x, to.y - q.at.y, to.z - q.at.z};
            q.rgba[1] = word(p + 0xc);
            if (shape == 2) {  // (a line covers, whatever its record says, and is there or not)
                q.shape = EffectQuad::Shape::Line, q.texture = -1, q.adds = false;
                q.fade_in = q.fade_out = 0;
                q.width = 1.0f / 448.0f;  // (a row of the original's picture)
            } else {
                q.shape = EffectQuad::Shape::Ribbon;
                q.width = number(p + 0x1c), q.width_end = q.width * number(p + 0x2c);
            }
        }
        all.emplace_back(std::clamp(static_cast<std::int32_t>(z * 4.0f), 0, 1023), q);
    }
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& [z, q] : all) out.push_back(q);
}

std::shared_ptr<const ParticleTextures> particle_textures(const formats::LevelCore& core) {
    auto made = std::make_shared<ParticleTextures>();
    for (const formats::TextureKind kind : {formats::TextureKind::Particle, formats::TextureKind::Effect}) {
        if (kind == formats::TextureKind::Effect) made->effects = static_cast<std::uint32_t>(made->all.size());
        for (std::size_t i = 0; i < core.textures[static_cast<std::size_t>(kind)].size(); ++i) {
            ParticleTextures::Image& image = made->all.emplace_back();
            formats::Texture t;
            std::string error;
            if (!formats::decode_bank_texture(core, kind, i, t, error) || t.mips.empty()) continue;
            image.w = t.width, image.h = t.height;
#ifdef RAC_TEXTURE_PACKS
            if (auto img = packs::lookup(t, 1)) {
                image.px.resize(size_t(t.width)*t.height);
                packs::copy(*img, 0, t.width, t.height, image.px.data(), true);
                continue;
            }
#endif
            for (const std::uint8_t c : t.mips[0]) {
                const std::uint32_t p = formats::palette_colour(t, c);
                image.px.push_back((p & 0xffffff) | std::min(255u, 2 * (p >> 24)) << 24);
            }
        }
    }
    return made;
}

ParticleDrawer::ParticleDrawer(gpu::Device& device, gpu::ShaderId first, int slots) : device_(device), renderer_(device, first, slots), staging_(static_cast<std::size_t>(slots)) {}
ParticleDrawer::~ParticleDrawer() {
    device_.wait_idle();
    for (gpu::Image* i : images_) device_.destroy(i);
    for (auto& s : staging_)
        for (gpu::Buffer* b : s) device_.destroy(b);
}

bool ParticleDrawer::begin_frame(int slot, const std::shared_ptr<const ParticleTextures>& textures, std::span<const EffectQuad> quads, std::string& error) {
    std::vector<gpu::Buffer*>& staging = staging_[static_cast<std::size_t>(slot)];
    for (gpu::Buffer* b : staging) device_.destroy(b);
    staging.clear();
    error.clear();
    if (textures == nullptr || textures == refused_) return false;
    if (textures != textures_) {
        // an array a size: a draw ends where the next quad's image is another
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::size_t>> sizes;
        for (std::size_t i = 0; i < textures->all.size(); ++i)
            if (!textures->all[i].px.empty()) sizes[{textures->all[i].w, textures->all[i].h}].push_back(i);
        std::vector<gpu::Image*> images;
        std::vector<scene::EffectTexture> in(textures->all.size());
        bool good = true;
        for (const auto& [size, list] : sizes) {
            const std::size_t bytes = std::size_t{4} * size.first * size.second;
            gpu::Image* image = device_.make_image(gpu::ImageKind::Texture, size.first, size.second, static_cast<std::uint32_t>(list.size()), 1);
            if (image != nullptr) images.push_back(image);
            gpu::Buffer* from = device_.make_buffer(gpu::BufferKind::Staging, bytes * list.size());
            if (from != nullptr) staging.push_back(from);
            good = image != nullptr && from != nullptr;
            if (!good) break;
            for (std::size_t l = 0; l < list.size(); ++l) {
                std::memcpy(static_cast<std::uint8_t*>(from->ptr) + bytes * l, textures->all[list[l]].px.data(), bytes);
                device_.upload_image(image, static_cast<std::uint32_t>(l), 0, from, bytes * l);
                scene::EffectTexture& t = in[list[l]];
                t.in.image = image, t.layer = static_cast<std::uint32_t>(l);
                t.in.sampler.linear = t.in.sampler.clamp_u = t.in.sampler.clamp_v = 1;
            }
            device_.sample(image);
        }
        device_.wait_idle();
        for (gpu::Image* i : good ? images_ : images) device_.destroy(i);
        if (!good) {
            error = "no memory for the particles' textures";
            refused_ = textures;
            return false;
        }
        images_ = std::move(images);
        textures_ = textures;
        renderer_.textures(in);
    }
    return renderer_.begin_frame(slot, quads);
}

}  // namespace rac::level

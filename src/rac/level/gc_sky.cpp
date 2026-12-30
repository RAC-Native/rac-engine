#ifdef RAC_TEXTURE_PACKS
#include <rac/texture_packs/packs.h>
#endif
#include <rac/level/gc_sky.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace rac::level {

using scene::Vec3;

namespace {
std::uint32_t doubled(std::uint32_t alpha) { return std::min(255u, 2 * (alpha & 0xff)) << 24; }
}  // namespace

std::shared_ptr<const SkyScene> make_sky(const formats::SkyModel& sky, std::span<const formats::Texture> textures) {
    auto made = std::make_shared<SkyScene>();
    SkyScene& m = *made;
    for (const formats::Texture& t : textures) {
        SkyScene::Image& i = m.images.emplace_back();
        i.w = t.width, i.h = t.height;
#ifdef RAC_TEXTURE_PACKS
        if (auto img = packs::lookup(t, 1)) {
            i.px.resize(size_t(t.width)*t.height);
            packs::copy(*img, 0, t.width, t.height, i.px.data(), true);
            continue;
        }
#endif
        for (const std::uint8_t c : t.mips[0]) {
            const std::uint32_t p = formats::palette_colour(t, c);
            i.px.push_back((p & 0xffffff) | doubled(p >> 24));
        }
    }
    for (const formats::SkyShell& shell : sky.shells) {
        std::map<std::int32_t, std::vector<std::uint32_t>> by_texture;
        for (const formats::SkyCluster& c : shell.clusters) {
            const auto first = static_cast<std::uint32_t>(m.vertices.size());
            for (std::size_t i = 0; i < c.vertices.size(); ++i) {
                const auto& p = c.vertices[i];
                scene::SkyVertex v;
                v.pos = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
                if (shell.textured) {
                    v.rgba = 0xffffffu | doubled(static_cast<std::uint32_t>(p[3]));
                    v.u = static_cast<float>(c.st[i][0]) / 4096.0f, v.v = static_cast<float>(c.st[i][1]) / 4096.0f;
                } else {
                    std::memcpy(&v.rgba, c.st[i].data(), 4);
                    v.rgba = (v.rgba & 0xffffff) | doubled(v.rgba >> 24);
                }
                m.vertices.push_back(v);
            }
            for (const auto& t : c.triangles) {
                if (shell.textured && t[3] >= textures.size()) {
                    ++m.left_out;
                    continue;
                }
                std::vector<std::uint32_t>& to = by_texture[shell.textured ? t[3] : -1];
                to.insert(to.end(), {first + t[0], first + t[1], first + t[2]});
            }
        }
        m.shells.push_back({static_cast<std::uint32_t>(m.ranges.size()), static_cast<std::uint32_t>(by_texture.size())});
        for (const auto& [texture, list] : by_texture) {
            m.ranges.push_back({static_cast<std::uint32_t>(m.indices.size()), static_cast<std::uint32_t>(list.size()), texture});
            m.indices.insert(m.indices.end(), list.begin(), list.end());
        }
    }
    return made;
}

scene::SkyPart sky_part(std::int32_t shell, const std::array<float, 3>& angles) {
    // about z, then y, then x: the rows of Rz Ry Rx, a point being a row
    const float cx = std::cos(angles[0]), sx = std::sin(angles[0]), cy = std::cos(angles[1]), sy = std::sin(angles[1]), cz = std::cos(angles[2]), sz = std::sin(angles[2]);
    const auto turned = [&](const Vec3& v) {
        const Vec3 a{v.x * cy + v.z * sy, v.y, -v.x * sy + v.z * cy};
        return Vec3{a.x, a.y * cx - a.z * sx, a.y * sx + a.z * cx};
    };
    return {shell, turned({cz, sz, 0}), turned({-sz, cz, 0}), turned({0, 0, 1})};
}

std::vector<scene::SkyPart> sky_parts(std::span<const std::uint8_t> memory, std::uint32_t at) {
    const auto half = [&](std::size_t a) { std::int16_t v = 0; if (a + 2 <= memory.size()) std::memcpy(&v, &memory[a], 2); return v; };
    const auto word = [&](std::size_t a) { std::uint32_t v = 0; if (a + 4 <= memory.size()) std::memcpy(&v, &memory[a], 4); return v; };
    std::vector<scene::SkyPart> parts;
    const std::int32_t shells = std::clamp<std::int32_t>(half(std::size_t{at} + 6), 0, 8);
    for (std::int32_t s = 0; s < shells; ++s) {
        const std::size_t shell = word(std::size_t{at} + 0x20 + 4 * static_cast<std::size_t>(s));
        std::array<float, 3> angles;
        for (std::size_t i = 0; i < 3; ++i) angles[i] = static_cast<float>(half(shell + 4 + 2 * i)) * 9.58738019e-05f;  // (pi / 0x8000)
        parts.push_back(sky_part(s, angles));
    }
    return parts;
}

SkyDrawer::SkyDrawer(gpu::Device& device, gpu::ShaderId first, int slots) : device_(device), renderer_(device, first, slots), staging_(static_cast<std::size_t>(slots)) {}
SkyDrawer::~SkyDrawer() {
    device_.wait_idle();
    for (gpu::Image* i : images_) device_.destroy(i);
    for (auto& s : staging_)
        for (gpu::Buffer* b : s) device_.destroy(b);
}

bool SkyDrawer::begin_frame(int slot, const std::shared_ptr<const SkyScene>& sky, std::span<const scene::SkyPart> parts, std::string& error) {
    std::vector<gpu::Buffer*>& staging = staging_[static_cast<std::size_t>(slot)];
    for (gpu::Buffer* b : staging) device_.destroy(b);
    staging.clear();
    error.clear();
    if (sky == nullptr || sky == refused_) return false;
    if (sky != sky_) {
        std::vector<gpu::Image*> images;
        std::vector<scene::Texture> textures;
        bool good = true;
        for (const SkyScene::Image& i : sky->images) {
            gpu::Image* image = device_.make_image(gpu::ImageKind::Texture, i.w, i.h, 1, 1);
            if (image != nullptr) images.push_back(image);
            gpu::Buffer* from = device_.make_buffer(gpu::BufferKind::Staging, i.px.size() * 4);
            if (from != nullptr) staging.push_back(from);
            good = image != nullptr && from != nullptr;
            if (!good) break;
            std::memcpy(from->ptr, i.px.data(), i.px.size() * 4);
            device_.upload_image(image, 0, 0, from, 0);
            device_.sample(image);
            scene::Texture t;
            t.image = image;
            t.sampler.linear = 1;
            textures.push_back(t);
        }
        // (the games give no depth with the textures: SkyMeshes::flat)
        if (!good || !renderer_.load({sky->vertices, sky->indices, sky->ranges, sky->shells, textures, true}, error)) {
            device_.wait_idle();
            for (gpu::Image* i : images) device_.destroy(i);
            if (error.empty()) error = "no memory for the sky";
            if (good) sky_ = nullptr;
            refused_ = sky;
            return false;
        }
        for (gpu::Image* i : images_) device_.destroy(i);  // (the renderer waited for the GPU)
        images_ = std::move(images);
        sky_ = sky;
    }
    return renderer_.begin_frame(slot, {parts, {}});
}

}  // namespace rac::level

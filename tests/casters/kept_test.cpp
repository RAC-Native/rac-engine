// The maps begun from a kept one (LevelCaster::keep) against the same drawn whole, on a headless Vulkan device: a made-up level, a walk through it,
// something hidden, something moved, something the wind sways. 77: no Vulkan here
#include <rac/level/casters.h>
#include <rac/scene/shaders.h>
#include <rac/vk/gpu_vk_device.h>
#include <rac/vk/vk_context.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <vector>

namespace vk = rac::vk;
namespace gpu = rac::gpu;
namespace scene = rac::scene;
namespace level = rac::level;
namespace look = rac::look;
using scene::Vec3;

namespace {
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("[kept] %s: %s\n", what, ok ? "ok" : "FAILED");
    g_bad += !ok;
}

constexpr std::uint32_t kAcross = 9;  // boxes a side of the level
struct Made {
    std::shared_ptr<level::LevelModel> model = std::make_shared<level::LevelModel>();
    Made() {
        level::LevelModel& m = *model;
        auto own = std::make_shared<level::OwnTextures>();
        m.colours.assign(1, 0xa0808080u);
        m.mesh.arrays.push_back({8, 8, {{level::kKinds, 0}}});
        m.mesh.textures.push_back({});
        m.textures = own;
        for (int i = 0; i < 8; ++i) {  // a box of 4 x 4 x 6
            scene::Vertex v;
            v.pos = {i & 1 ? 2.0f : -2.0f, i & 2 ? 2.0f : -2.0f, i & 4 ? 6.0f : 0.0f};
            v.colours = scene::vertex_colour(0);
            m.mesh.vertices.push_back(v);
        }
        for (const std::uint32_t i : {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5}) m.mesh.indices.push_back(i);
        scene::Range r;
        r.index_count = static_cast<std::uint32_t>(m.mesh.indices.size());
        m.mesh.ranges.push_back(r);
        scene::Mesh mesh;
        for (auto& p : mesh.part) p = {0, 1};
        m.meshes.push_back(mesh);
        for (const bool sways : {false, true}) {
            scene::WorldClass c;
            c.kind = sways ? scene::WorldKind::Shrub : scene::WorldKind::Tie;
            c.sway = sways, c.first_instance = static_cast<std::uint32_t>(m.instances.size()), c.max_distance = 1000;
            for (std::uint32_t i = 0; i < kAcross * kAcross; ++i) {
                scene::WorldInstance in;
                scene::Placement p;
                p.pos = {30.0f * static_cast<float>(i % kAcross) + (sways ? 11.0f : 0.0f), 30.0f * static_cast<float>(i / kAcross), static_cast<float>(i % 7)};
                in.bounds = {{p.pos.x, p.pos.y, p.pos.z + 3}, 4.2f}, in.distance = 1000, in.phase = static_cast<std::uint16_t>(i);
                m.instances.push_back(in), m.placements.push_back(p);
            }
            c.instance_count = kAcross * kAcross;
            m.classes.push_back(c);
        }
    }
};
}  // namespace

int main() {
    if (!vk::init(nullptr, false, true)) return std::printf("[kept] no Vulkan device\n"), 77;
    {
        std::mutex queue;
        const std::unique_ptr<gpu::Device> device = vk::create_gpu_device(vk::gpu_context_from_rac_vk(&queue));
        const std::vector<gpu::ShaderBlob> blobs = scene::scene_shaders(1);
        gpu::ShaderTable table;
        table.blobs = blobs.data(), table.count = static_cast<std::uint32_t>(blobs.size());
        std::string error;
        if (!device->init(table, vk::kFramesInFlight, error)) return std::printf("[kept] %s\n", error.c_str()), 1;
        const Made made;
        const level::LevelModel& m = *made.model;
        level::CastFrames frames[2];
        level::ColourTable colours[2];
        level::LevelCaster whole(*device, 1, vk::kFramesInFlight, frames[0]), kept(*device, 1, vk::kFramesInFlight, frames[1]);
        level::LevelCaster* const casters[2] = {&whole, &kept};
        constexpr int kTexels = 512;
        vk::GpuImage maps[2][look::kCascades];
        for (auto& of : maps)
            for (vk::GpuImage& map : of)
                vk::create_image(kTexels, kTexels, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, map);
        look::CascadeFit fit;
        look::CascadeOptions options;
        options.texels = kTexels, options.keep = false;
        // (behind the eye, whose view for the casters is as wide as can be: so keep_casters leaves out nothing by the view, as in a kept map)
        const Vec3 sun{-0.36f, -0.48f, 0.8f};
        std::size_t apart = 0, filled = 0;
        float worst = 0;
        auto classes = m.classes;
        auto instances = m.instances;
        level::LevelCaster::Stats total{};
        std::uint32_t first_drawn = 0;
        constexpr std::uint32_t kFrames = 150;
        for (std::uint32_t id = 1; id <= kFrames; ++id) {
            const float t = static_cast<float>(id), turn = id < 40 ? 0.02f * t : 0.8f;  // (turns, then walks, then stands)
            look::CascadeView v;
            const float walked = 0.4f * std::clamp(t - 40.0f, 0.0f, 60.0f);
            v.eye = {100 + walked * std::sin(turn), 90 + walked * std::cos(turn), 4};
            v.ahead = {std::sin(turn), std::cos(turn), 0}, v.right = {std::cos(turn), -std::sin(turn), 0}, v.up = {0, 0, 1};
            fit.fit(v, sun, options);
            std::vector<scene::Moved> moved;
            const std::uint32_t mover = 3 * kAcross + 4;
            if (id == 110) instances[4 * kAcross + 4].zone_groups = 0;
            if (id >= 120) {
                scene::Placement p = m.placements[mover];
                p.pos.x += 0.1f * (t - 119);
                instances[mover].bounds.centre.x = p.pos.x;
                moved.push_back({mover, p, instances[mover].bounds});
            }
            for (int w = 0; w < 2; ++w) {
                level::WorldFrame world;
                world.model = made.model;
                world.view.eye = v.eye, world.view.right = v.right, world.view.up = v.up, world.view.forward = v.ahead;
                world.view.tan_x = world.view.tan_y = 100;
                world.moved = moved;
                level::CastFrame f;
                f.id = id, f.classes = classes, f.instances = instances;
                f.wind.time = t, f.wind.lean = 0.05f, f.wind.gust_x = 1, f.wind.reach = 400;
                frames[w].put(std::move(f), std::move(world), colours[w]);
            }
            vk::begin_frame(64, 48, 0, 0, 0);
            for (int w = 0; w < 2; ++w) {
                std::string why;
                vk::end_rendering();
                if (!casters[w]->begin(vk::cmd(), vk::frame_index(), true, id, why)) check(false, "begin");
                for (int k = 0; k < look::kCascades; ++k) {
                    vk::end_rendering();
                    if (w == 1) kept.keep(vk::cmd(), vk::frame_index(), k, fit.at[k]);
                    vk::GpuImage& map = maps[w][k];
                    vk::transition_image(vk::cmd(), map, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
                    vk::RenderTarget target{};
                    target.depth_view = map.view, target.depth_image = map.image, target.depth_format = map.format, target.width = target.height = kTexels;
                    vk::set_scissor(false);
                    vk::set_viewport(0, 0, kTexels, kTexels);
                    vk::push_target_deferred(target, false, nullptr, true, 1.0f);
                    vk::ensure_rendering();
                    casters[w]->draw(vk::cmd(), vk::frame_index(), VK_FORMAT_D32_SFLOAT, fit.at[k], w == 1 ? k : -1);
                    vk::pop_target();
                }
            }
            vk::end_frame(), vk::wait_idle();
            for (int k = 0; k < look::kCascades; ++k) {
                std::vector<float> d[2];
                for (int w = 0; w < 2; ++w) {
                    d[w].resize(std::size_t{kTexels} * kTexels);
                    vk::read_image_region(maps[w][k], VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, kTexels, kTexels, 4, d[w].data());
                }
                for (std::size_t i = 0; i < d[0].size(); ++i) {
                    const float off = std::fabs(d[0][i] - d[1][i]);
                    filled += d[0][i] < 1.0f, apart += off > 2e-5f, worst = std::max(worst, off);
                }
            }
            const auto s = kept.take_stats();
            total.maps += s.maps, total.kept += s.kept, total.kept_drawn += s.kept_drawn, total.triangles += s.triangles;
            if (id == 1) first_drawn = s.kept_drawn;
        }
        const auto all = whole.take_stats();
        std::printf("[kept] %u maps, %u begun from a kept one, %u kept ones drawn; %llu triangles, %llu without; of %zu texels with something %zu apart, the most by %g\n",
                    total.maps, total.kept, total.kept_drawn, static_cast<unsigned long long>(total.triangles), static_cast<unsigned long long>(all.triangles), filled, apart,
                    static_cast<double>(worst));
        check(filled > 100000, "the maps have the level");
        // (a thing's edge may fall on either side of a texel's middle: the box's matrix rounds another way)
        check(apart * 10000 < filled, "the same depths, begun from a kept map or not");
        check(first_drawn == look::kCascades, "kept from the first frame");
        check(total.kept * 10 > total.maps * 7, "most maps begun from a kept one");
        check(total.kept_drawn * 5 < total.kept, "and few of those drawn");
        for (auto& of : maps)
            for (vk::GpuImage& map : of) vk::destroy_image(map);
    }
    vk::shutdown();
    std::printf(g_bad ? "[kept] %d failed\n" : "[kept] all good\n", g_bad);
    return g_bad != 0;
}

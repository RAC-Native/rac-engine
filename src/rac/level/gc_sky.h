// rac/level/gc_sky.h: the sky of RAC2, RAC3 and Deadlocked for the native sky renderer (rac/scene/sky_renderer.h): a level's shells,
// made once from the disc, and how the game has turned each of them in a frame.
#pragma once

#include <rac/formats/sky.h>
#include <rac/scene/sky_renderer.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rac::level {

// Never changed once made: any thread may read it
struct SkyScene {
    struct Image {
        std::uint32_t w = 0, h = 0;
        std::vector<std::uint32_t> px;  // R G B A, 255 = 1
    };
    std::vector<scene::SkyVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<scene::SkyRange> ranges;
    std::vector<scene::SkyMeshes::Shell> shells;
    std::vector<Image> images;
    std::size_t left_out = 0;  // triangles that name no texture
};
std::shared_ptr<const SkyScene> make_sky(const formats::SkyModel& sky, std::span<const formats::Texture> textures);

// A shell turned by the game's three angles, in radians
scene::SkyPart sky_part(std::int32_t shell, const std::array<float, 3>& angles);
// RAC3's and Deadlocked's: every shell as the sky at `at` in the memory has it, after the game has turned them for the frame
std::vector<scene::SkyPart> sky_parts(std::span<const std::uint8_t> memory, std::uint32_t at);

// A level's sky on a device. One thread's, the device's
class SkyDrawer {
public:
    // `first`: rac/scene/shaders.h's `sky`; `slots`: the device's
    SkyDrawer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~SkyDrawer();
    SkyDrawer(const SkyDrawer&) = delete;
    SkyDrawer& operator=(const SkyDrawer&) = delete;
    // As LevelDrawer::begin_frame. `parts`: kept by the caller until the frame's draw
    bool begin_frame(int slot, const std::shared_ptr<const SkyScene>& sky, std::span<const scene::SkyPart> parts, std::string& error);
    bool draw(const scene::View& view) { return renderer_.draw(view); }  // in LevelDrawer::draw's `between`

private:
    gpu::Device& device_;
    scene::SkyRenderer renderer_;
    std::shared_ptr<const SkyScene> sky_, refused_;
    std::vector<gpu::Image*> images_;
    std::vector<std::vector<gpu::Buffer*>> staging_;
};

}  // namespace rac::level

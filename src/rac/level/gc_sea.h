// rac/level/gc_sea.h: the sea of RAC3's levels for the native surface renderer (rac/scene/surface_renderer.h): a level plane of water to
// the horizon, eight waves added up, that mirrors a picture of a sky. The game's code makes a fan of vertices before the camera with a VU1
// program of its own every frame; here it is made from what the sea's moby says, for any view. Only RAC3's has been read.
#pragma once

#include <rac/level/gc_particles.h>
#include <rac/scene/surface_renderer.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rac::level {

struct SeaTables {
    std::uint32_t waves = 0;  // the eight waves, 0x1c bytes each (a place, not a pointer)
    std::uint32_t clock = 0;  // the frames so far, 60 a second
    std::uint32_t shade = 0;  // a float: how much the waves' slopes change the bottom's light (0: they do not)
    // where the game keeps what it draws between the ties and the shrubs, for who has no hook on the sea's function: how many there are, their
    // functions, their mobys; and which function is the sea's
    std::uint32_t draw_count = 0, draws = 0, draw_mobys = 0, function = 0;
};

struct Sea {
    float height = 0;
    float time = 0;  // seconds
    struct Wave {
        float height = 0, phase = 0, x = 0, y = 0, speed = 0;  // height * sin(x * px + y * py + speed * time + phase)
    };
    std::array<Wave, 8> waves;  // the first four reach farther than the others
    // two layers, one over the other: what is at the bottom, flat or with a picture that moves; what it mirrors, by the normal and the eye
    struct Layer {
        std::int32_t texture = -1;  // ParticleTextures'; -1: none
        std::uint32_t rgb = 0x808080u;
        float opacity = 0;  // 1: nothing is seen through it
    } bottom, mirrored;
    float shade = 0;                 // the bottom's light: more by so much of the slope away from who looks
    float size = 1;                  // its picture: how wide in the world
    float moved_x = 0, moved_y = 0;  // and where it is now
};
// The sea that a moby is: its own data (moby + 0x68). For a hook on the game's function, which is then not called
Sea read_sea(std::span<const std::uint8_t> memory, const SeaTables& t, const ParticleTextures& textures, std::uint32_t data);
// The same from the game's list of what it draws; none: the level has none, or it is not drawn in this frame
std::optional<Sea> find_sea(std::span<const std::uint8_t> memory, const SeaTables& t, const ParticleTextures& textures);

// Its surface as `view` sees it, added to what is there. Nothing from under the water: the original's is not drawn there either
void make_sea(const Sea& sea, const scene::View& view, std::vector<scene::SurfaceVertex>& vertices, std::vector<scene::SurfaceBatch>& batches);

// The sea on a device, and the other surfaces whose textures are the effects' (rac/level/gc_pools.h). One thread's, the device's
class SeaDrawer {
public:
    // `first`: rac/scene/shaders.h's `surface`; `slots`: the device's
    SeaDrawer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~SeaDrawer();
    SeaDrawer(const SeaDrawer&) = delete;
    SeaDrawer& operator=(const SeaDrawer&) = delete;
    // As LevelDrawer::begin_frame; a sea (or null: none now) whose textures count in `textures`, and surfaces that are drawn after it, theirs too
    bool begin_frame(int slot, const std::shared_ptr<const ParticleTextures>& textures, const Sea* sea, const scene::View& view, std::string& error,
                     std::span<const scene::SurfaceVertex> more = {}, std::span<const scene::SurfaceBatch> more_batches = {});
    // After what covers and the sky, before what mixes: it hides what is under it, by its depth
    bool draw(const scene::View& view) { return renderer_.draw(view); }

private:
    gpu::Device& device_;
    scene::SurfaceRenderer renderer_;
    std::shared_ptr<const ParticleTextures> textures_, refused_;
    std::vector<std::int32_t> used_;  // what `images_` are made from
    std::vector<gpu::Image*> images_;
    std::vector<std::vector<gpu::Buffer*>> staging_;
    std::vector<scene::SurfaceVertex> vertices_;
    std::vector<scene::SurfaceBatch> batches_;
};

}  // namespace rac::level

// rac/level/gc_particles.h: the particles of RAC2, RAC3 and Deadlocked for the native effect renderer (rac/scene/effect_renderer.h), from the game's pool:
// records of 64 bytes, RAC1's layout. The game's pass, its sorting and its VU1 program are what is not run.
#pragma once

#include <rac/formats/level_core.h>
#include <rac/scene/effect_renderer.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rac::level {

struct ParticleTables {
    std::uint32_t pool = 0;  // -> the records
    std::uint32_t last = 0;  // the number of the last one (-1: none)
    std::uint32_t far = 0;   // the farthest any is seen, 4096 = 1
    std::uint32_t sine = 0;  // the 256 floats a particle's turn looks up (a place, not a pointer)
    bool far_15 = true;      // RAC3 and Deadlocked: a far range of 15 is as far as any is seen. RAC2: 480, as RAC1
};
// The frame's, in the order the game draws them: far to near by quarters of a unit, the later record first. `unknown`: those whose way
// of mixing is neither of the two that are known (drawn as covering)
void read_particles(std::span<const std::uint8_t> memory, const ParticleTables& t, const scene::View& view, std::vector<scene::EffectQuad>& out, std::size_t& unknown);

// The level's particle textures, from the disc, then those of its other effects: what a quad's `texture` counts in. Those that cannot be
// read are empty
struct ParticleTextures {
    struct Image {
        std::uint32_t w = 0, h = 0;
        std::vector<std::uint32_t> px;  // R G B A, 255 = 1
    };
    std::vector<Image> all;
    std::uint32_t effects = 0;  // the first that is not a particle's
};
std::shared_ptr<const ParticleTextures> particle_textures(const formats::LevelCore& core);

// A level's particles on a device. One thread's, the device's
class ParticleDrawer {
public:
    // `first`: rac/scene/shaders.h's `effect`; `slots`: the device's
    ParticleDrawer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~ParticleDrawer();
    ParticleDrawer(const ParticleDrawer&) = delete;
    ParticleDrawer& operator=(const ParticleDrawer&) = delete;
    // As LevelDrawer::begin_frame
    bool begin_frame(int slot, const std::shared_ptr<const ParticleTextures>& textures, std::span<const scene::EffectQuad> quads, std::string& error);
    bool draw(const scene::View& view) { return renderer_.draw(view); }  // after all that covers
    scene::EffectRenderer& renderer() { return renderer_; }

private:
    gpu::Device& device_;
    scene::EffectRenderer renderer_;
    std::shared_ptr<const ParticleTextures> textures_, refused_;
    std::vector<gpu::Image*> images_;
    std::vector<std::vector<gpu::Buffer*>> staging_;
};

}  // namespace rac::level

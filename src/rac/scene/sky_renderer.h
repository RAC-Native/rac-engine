// rac/scene/sky_renderer.h: the sky (Sky of rac/facade/scene.h) drawn natively on rac::gpu::Device (docs/native-engine.md, N4): shells
// round the eye, each turned on its own and mixed over the ones before, and stars.
//
// It lies as far as the depth goes and tests it, so it is drawn after what covers (WorldRenderer::draw's `between`): each of its
// shells covers the whole screen, and only the pixels where the sky is seen are shaded.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>
#include <rac/scene/world_renderer.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace rac::scene {

// The shaders this renderer needs in the device's table, from `first` on
enum SkyShader : std::uint32_t {
    kSkyVert,        // sky.vert
    kSkySpriteVert,  // sky.vert, SPRITE
    kSkyFrag,        // sky.frag
    kSkySpriteFrag,  // sky.frag, SPRITE
    kSkyShaders
};

struct SkyVertex {
    Vec3 pos;                  // from the eye; its length does not matter
    std::uint32_t rgba = ~0u;  // 255 = 1
    float u = 0, v = 0;
};
static_assert(sizeof(SkyVertex) == 24);
struct SkyRange {
    std::uint32_t first_index = 0, index_count = 0;
    std::int32_t texture = -1;  // in SkyMeshes::textures; -1: its vertices' colours alone
};
struct SkyMeshes {
    struct Shell {
        std::uint32_t first = 0, count = 0;  // ranges
    };
    std::span<const SkyVertex> vertices;
    std::span<const std::uint32_t> indices;
    std::span<const SkyRange> ranges;
    std::span<const Shell> shells;
    std::span<const Texture> textures;  // layer 0 of each
    // the shells' textures and colours go straight across each triangle on the picture, as on the PS2 when a game gives no depth with
    // them (Q = 1): what such a game's clouds look like. Not so: in perspective
    bool flat = false;
};

class SkyRenderer {
public:
    SkyRenderer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~SkyRenderer();
    SkyRenderer(const SkyRenderer&) = delete;
    SkyRenderer& operator=(const SkyRenderer&) = delete;

    // A level's sky, in place of the one before (it waits for the GPU); the images are the caller's, kept while loaded
    bool load(const SkyMeshes& meshes, std::string& error);
    // Before a frame's draws, its slot already waited for; `sky`'s parts are read by draw. False: out of memory, no stars this frame
    bool begin_frame(int slot, const Sky& sky);
    bool draw(const View& view);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace rac::scene

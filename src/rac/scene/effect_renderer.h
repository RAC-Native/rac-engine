// rac/scene/effect_renderer.h: the effects (EffectQuad of rac/facade/scene.h: smoke, sparks, beams, trails, glows) drawn natively on
// rac::gpu::Device (docs/native-engine.md, N4): flat things with four corners, in the order they are given, over what is drawn.
//
// The quads of a frame are one buffer, and the shader makes their vertices. What adds light and what covers go in the same draw, so
// their order costs nothing: a draw ends only where the next quad's texture is in another image.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>
#include <rac/scene/world_renderer.h>

#include <cstdint>
#include <memory>
#include <span>

namespace rac::scene {

// The shaders this renderer needs in the device's table, from `first` on
enum EffectShader : std::uint32_t {
    kEffectVert,  // effect.vert
    kEffectFrag,  // effect.frag
    kEffectShaders
};

struct EffectTexture {
    Texture in;
    std::uint32_t layer = 0;
};

class EffectRenderer {
public:
    EffectRenderer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~EffectRenderer();
    EffectRenderer(const EffectRenderer&) = delete;
    EffectRenderer& operator=(const EffectRenderer&) = delete;

    // What EffectQuad::texture counts in; the images are the caller's, kept while they are here and no frame that drew them runs
    void textures(std::span<const EffectTexture> all);
    // Before a frame's draws, its slot already waited for. False: out of memory, nothing to draw this frame
    bool begin_frame(int slot, std::span<const EffectQuad> quads);
    // After begin_frame, record more quads interleaved with GS draws. False
    // if empty or out of room. Earlier draws keep their buffer and offsets.
    bool append(std::span<const EffectQuad> quads, std::uint32_t& first);
    // The quads [first, first + count) of the frame's
    bool draw(const View& view, std::uint32_t first = 0, std::uint32_t count = ~0u);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace rac::scene

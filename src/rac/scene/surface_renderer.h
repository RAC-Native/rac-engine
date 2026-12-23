// rac/scene/surface_renderer.h: the surfaces a game moves by itself (SurfaceBatch of rac/facade/scene.h: seas, lava, flows, glows on the
// ground) drawn natively on rac::gpu::Device (docs/native-engine.md, N4): triangles in the world, in the order they are given.
//
// Their vertices are written once into the frame's buffers and the shader reads them from there. Solid, covering and adding are one
// pipeline: the pixel shader gives each its colour by how much there is of it.
// A surface of many pictures (SurfaceBatch::layers) is one draw too, its pictures put together in the shader.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>
#include <rac/scene/effect_renderer.h>

#include <cstdint>
#include <memory>
#include <span>

namespace rac::scene {

// The shaders this renderer needs in the device's table, from `first` on
enum SurfaceShader : std::uint32_t {
    kSurfaceVert,  // surface.vert
    kSurfaceFrag,  // surface.frag
    kSurfaceLayersVert,  // surface_layers.vert
    kSurfaceLayersFrag,  // surface_layers.frag
    kSurfaceShaders
};

class SurfaceRenderer {
public:
    SurfaceRenderer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~SurfaceRenderer();
    SurfaceRenderer(const SurfaceRenderer&) = delete;
    SurfaceRenderer& operator=(const SurfaceRenderer&) = delete;

    // What SurfaceBatch::texture counts in; the images are the caller's, kept while they are here and no frame that drew them runs
    void textures(std::span<const EffectTexture> all);
    // Before a frame's surfaces, its slot already waited for: the ones it held are forgotten
    void begin_frame(int slot);
    // Surfaces for the frame, also between its draws. The first one's number, ~0: out of memory, none added
    std::uint32_t add(std::span<const SurfaceVertex> vertices, std::span<const SurfaceBatch> batches);
    // The frame's batches [first, first + count)
    bool draw(const View& view, std::uint32_t first = 0, std::uint32_t count = ~0u);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace rac::scene

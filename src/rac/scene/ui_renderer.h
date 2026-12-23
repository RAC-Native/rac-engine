// rac/scene/ui_renderer.h: the interface (UiDrawList of rac/facade/scene.h: HUD, menus, text) drawn natively on rac::gpu::Device
// (docs/native-engine.md, N5): triangles on a sheet that keeps its shape, over the picture, in the order they are given.
//
// It knows no widget and no font: a game lays its interface out and says only which side of a wide view a thing belongs to.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/facade/scene.h>
#include <rac/scene/effect_renderer.h>

#include <cstdint>
#include <memory>
#include <span>

namespace rac::scene {

// The shaders this renderer needs in the device's table, from `first` on
enum UiShader : std::uint32_t {
    kUiVert,  // ui.vert
    kUiFrag,  // ui.frag
    kUiShaders
};

class UiRenderer {
public:
    UiRenderer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~UiRenderer();
    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;

    // What UiBatch::texture counts in; the images are the caller's, kept while they are here and no frame that drew them runs
    void textures(std::span<const EffectTexture> all);
    // Before a frame's lists, its slot already waited for
    void begin_frame(int slot);
    // A list over `area` of the rendering, which the viewport and the scissor are left at. Any number a frame: one for each view
    bool draw(const gpu::Rect& area, const UiDrawList& list);

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// Where the sheet's x and y are in a view of w by h pixels: x * x[0] + x[1], y * y[0] + y[1], from its first column and row. (For a game that asks
// what the pointer is on)
struct UiPlace {
    float x[2], y[2];
};
UiPlace ui_place(const UiDrawList& list, UiBatch::Side side, float w, float h);

}  // namespace rac::scene

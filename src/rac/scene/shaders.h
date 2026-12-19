// rac/scene/shaders.h: every shader of the native renderers for a Vulkan device's table, compiled with the game: after the engine's
// add_subdirectory, rac_engine_scene_shaders(<glslc>) (cmake/RacEngine.cmake), and the target rac::scene_shaders linked. (A Metal device's
// are the game's to make from the same files.)
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/scene/cast.h>
#include <rac/scene/effect_renderer.h>
#include <rac/scene/light.h>
#include <rac/scene/movie_renderer.h>
#include <rac/scene/shadow_renderer.h>
#include <rac/scene/sky_renderer.h>
#include <rac/scene/surface_renderer.h>
#include <rac/scene/ui_renderer.h>
#include <rac/scene/world_renderer.h>

#include <vector>

namespace rac::scene {

// Where each renderer's are, from an id of the game's on: what their constructors, set_cut, set_light and cast take
struct SceneShaders {
    gpu::ShaderId world, cut, lit, cast, shadow, sky, effect, surface, ui;
    gpu::ShaderId object;  // object.vert
    gpu::ShaderId shine;   // (WorldRenderer::set_shine)
    gpu::ShaderId movie;
    gpu::ShaderId end;     // the first one after them all
};
constexpr SceneShaders scene_shader_ids(gpu::ShaderId first) {
    SceneShaders s{};
    s.world = first;
    s.cut = s.world + kWorldShaders;
    s.lit = s.cut + kCutShaders;
    s.cast = s.lit + kLitShaders;
    s.shadow = s.cast + kCastShaders;
    s.sky = s.shadow + kShadowShaders;
    s.effect = s.sky + kSkyShaders;
    s.surface = s.effect + kEffectShaders;
    s.ui = s.surface + kSurfaceShaders;
    s.object = s.ui + kUiShaders;
    s.shine = s.object + 1;
    s.movie = s.shine + kShineShaders;
    s.end = s.movie + kMovieShaders;
    return s;
}
// Their blobs, to add to the game's own (what they point to lives as long as the program)
std::vector<gpu::ShaderBlob> scene_shaders(gpu::ShaderId first);

}  // namespace rac::scene

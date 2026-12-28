// See shaders.h. The words are glslc's, made by rac_engine_scene_shaders (cmake/RacEngine.cmake: its list is this one's).
#include <rac/scene/shaders.h>

namespace rac::scene {

namespace {

constexpr std::uint32_t world_vert[] = {
#include "scene_spv/world_vert.inc"
};
constexpr std::uint32_t world_frag[] = {
#include "scene_spv/world_frag.inc"
};
constexpr std::uint32_t world_cutout_frag[] = {
#include "scene_spv/world_cutout_frag.inc"
};
constexpr std::uint32_t world_fringe_frag[] = {
#include "scene_spv/world_fringe_frag.inc"
};
constexpr std::uint32_t world_terrain_vert[] = {
#include "scene_spv/world_terrain_vert.inc"
};
constexpr std::uint32_t world_stand_in_vert[] = {
#include "scene_spv/world_stand_in_vert.inc"
};
constexpr std::uint32_t world_near_vert[] = {
#include "scene_spv/world_near_vert.inc"
};
constexpr std::uint32_t world_near_terrain_vert[] = {
#include "scene_spv/world_near_terrain_vert.inc"
};
constexpr std::uint32_t world_near_stand_in_vert[] = {
#include "scene_spv/world_near_stand_in_vert.inc"
};
constexpr std::uint32_t world_object_frag[] = {
#include "scene_spv/world_object_frag.inc"
};
constexpr std::uint32_t world_object_cutout_frag[] = {
#include "scene_spv/world_object_cutout_frag.inc"
};
constexpr std::uint32_t world_object_fringe_frag[] = {
#include "scene_spv/world_object_fringe_frag.inc"
};
constexpr std::uint32_t world_cut_vert[] = {
#include "scene_spv/world_cut_vert.inc"
};
constexpr std::uint32_t world_cut_terrain_vert[] = {
#include "scene_spv/world_cut_terrain_vert.inc"
};
constexpr std::uint32_t world_cut_stand_in_vert[] = {
#include "scene_spv/world_cut_stand_in_vert.inc"
};
constexpr std::uint32_t world_near_cut_vert[] = {
#include "scene_spv/world_near_cut_vert.inc"
};
constexpr std::uint32_t world_near_cut_terrain_vert[] = {
#include "scene_spv/world_near_cut_terrain_vert.inc"
};
constexpr std::uint32_t world_near_cut_stand_in_vert[] = {
#include "scene_spv/world_near_cut_stand_in_vert.inc"
};
constexpr std::uint32_t object_cut_vert[] = {
#include "scene_spv/object_cut_vert.inc"
};
constexpr std::uint32_t world_lit_vert[] = {
#include "scene_spv/world_lit_vert.inc"
};
constexpr std::uint32_t world_lit_terrain_vert[] = {
#include "scene_spv/world_lit_terrain_vert.inc"
};
constexpr std::uint32_t world_lit_stand_in_vert[] = {
#include "scene_spv/world_lit_stand_in_vert.inc"
};
constexpr std::uint32_t world_near_lit_vert[] = {
#include "scene_spv/world_near_lit_vert.inc"
};
constexpr std::uint32_t world_near_lit_terrain_vert[] = {
#include "scene_spv/world_near_lit_terrain_vert.inc"
};
constexpr std::uint32_t world_near_lit_stand_in_vert[] = {
#include "scene_spv/world_near_lit_stand_in_vert.inc"
};
constexpr std::uint32_t world_lit_frag[] = {
#include "scene_spv/world_lit_frag.inc"
};
constexpr std::uint32_t world_lit_cutout_frag[] = {
#include "scene_spv/world_lit_cutout_frag.inc"
};
constexpr std::uint32_t world_lit_fringe_frag[] = {
#include "scene_spv/world_lit_fringe_frag.inc"
};
constexpr std::uint32_t object_lit_vert[] = {
#include "scene_spv/object_lit_vert.inc"
};
constexpr std::uint32_t world_lit_object_frag[] = {
#include "scene_spv/world_lit_object_frag.inc"
};
constexpr std::uint32_t world_lit_object_cutout_frag[] = {
#include "scene_spv/world_lit_object_cutout_frag.inc"
};
constexpr std::uint32_t world_lit_object_fringe_frag[] = {
#include "scene_spv/world_lit_object_fringe_frag.inc"
};
constexpr std::uint32_t world_terrain_cast_vert[] = {
#include "scene_spv/world_terrain_cast_vert.inc"
};
constexpr std::uint32_t cast_frag[] = {
#include "scene_spv/cast_frag.inc"
};
constexpr std::uint32_t cast_cutout_frag[] = {
#include "scene_spv/cast_cutout_frag.inc"
};
constexpr std::uint32_t cast_kept_frag[] = {
#include "scene_spv/cast_kept_frag.inc"
};
constexpr std::uint32_t shadow_vert[] = {
#include "scene_spv/shadow_vert.inc"
};
constexpr std::uint32_t shadow_cover_vert[] = {
#include "scene_spv/shadow_cover_vert.inc"
};
constexpr std::uint32_t shadow_frag[] = {
#include "scene_spv/shadow_frag.inc"
};
constexpr std::uint32_t sky_vert[] = {
#include "scene_spv/sky_vert.inc"
};
constexpr std::uint32_t sky_sprite_vert[] = {
#include "scene_spv/sky_sprite_vert.inc"
};
constexpr std::uint32_t sky_frag[] = {
#include "scene_spv/sky_frag.inc"
};
constexpr std::uint32_t sky_sprite_frag[] = {
#include "scene_spv/sky_sprite_frag.inc"
};
constexpr std::uint32_t effect_vert[] = {
#include "scene_spv/effect_vert.inc"
};
constexpr std::uint32_t effect_frag[] = {
#include "scene_spv/effect_frag.inc"
};
constexpr std::uint32_t surface_vert[] = {
#include "scene_spv/surface_vert.inc"
};
constexpr std::uint32_t surface_frag[] = {
#include "scene_spv/surface_frag.inc"
};
constexpr std::uint32_t surface_layers_vert[] = {
#include "scene_spv/surface_layers_vert.inc"
};
constexpr std::uint32_t surface_layers_frag[] = {
#include "scene_spv/surface_layers_frag.inc"
};
constexpr std::uint32_t movie_vert[] = {
#include "scene_spv/movie_vert.inc"
};
constexpr std::uint32_t movie_convert_frag[] = {
#include "scene_spv/movie_convert_frag.inc"
};
constexpr std::uint32_t movie_frag[] = {
#include "scene_spv/movie_frag.inc"
};
constexpr std::uint32_t ui_vert[] = {
#include "scene_spv/ui_vert.inc"
};
constexpr std::uint32_t ui_frag[] = {
#include "scene_spv/ui_frag.inc"
};
constexpr std::uint32_t object_vert[] = {
#include "scene_spv/object_vert.inc"
};
constexpr std::uint32_t world_shine_vert[] = {
#include "scene_spv/world_shine_vert.inc"
};
constexpr std::uint32_t world_near_shine_vert[] = {
#include "scene_spv/world_near_shine_vert.inc"
};
constexpr std::uint32_t shine_frag[] = {
#include "scene_spv/shine_frag.inc"
};

}  // namespace

std::vector<gpu::ShaderBlob> scene_shaders(gpu::ShaderId first) {
    using enum gpu::ShaderStage;
    const SceneShaders s = scene_shader_ids(first);
    return {
        {s.world + kWorldVert, Vertex, world_vert, sizeof world_vert},
        {s.world + kAffineFrag, Fragment, world_frag, sizeof world_frag},
        {s.world + kAffineCutoutFrag, Fragment, world_cutout_frag, sizeof world_cutout_frag},
        {s.world + kAffineFringeFrag, Fragment, world_fringe_frag, sizeof world_fringe_frag},
        {s.world + kTerrainVert, Vertex, world_terrain_vert, sizeof world_terrain_vert},
        {s.world + kStandInVert, Vertex, world_stand_in_vert, sizeof world_stand_in_vert},
        {s.world + kNearWorldVert, Vertex, world_near_vert, sizeof world_near_vert},
        {s.world + kNearTerrainVert, Vertex, world_near_terrain_vert, sizeof world_near_terrain_vert},
        {s.world + kNearStandInVert, Vertex, world_near_stand_in_vert, sizeof world_near_stand_in_vert},
        {s.world + kWorldFrag, Fragment, world_object_frag, sizeof world_object_frag},
        {s.world + kWorldCutoutFrag, Fragment, world_object_cutout_frag, sizeof world_object_cutout_frag},
        {s.world + kWorldFringeFrag, Fragment, world_object_fringe_frag, sizeof world_object_fringe_frag},
        {s.cut + kCutWorldVert, Vertex, world_cut_vert, sizeof world_cut_vert},
        {s.cut + kCutTerrainVert, Vertex, world_cut_terrain_vert, sizeof world_cut_terrain_vert},
        {s.cut + kCutStandInVert, Vertex, world_cut_stand_in_vert, sizeof world_cut_stand_in_vert},
        {s.cut + kNearCutWorldVert, Vertex, world_near_cut_vert, sizeof world_near_cut_vert},
        {s.cut + kNearCutTerrainVert, Vertex, world_near_cut_terrain_vert, sizeof world_near_cut_terrain_vert},
        {s.cut + kNearCutStandInVert, Vertex, world_near_cut_stand_in_vert, sizeof world_near_cut_stand_in_vert},
        {s.cut + kCutObjectVert, Vertex, object_cut_vert, sizeof object_cut_vert},
        {s.lit + kLitWorldVert, Vertex, world_lit_vert, sizeof world_lit_vert},
        {s.lit + kLitTerrainVert, Vertex, world_lit_terrain_vert, sizeof world_lit_terrain_vert},
        {s.lit + kLitStandInVert, Vertex, world_lit_stand_in_vert, sizeof world_lit_stand_in_vert},
        {s.lit + kNearLitWorldVert, Vertex, world_near_lit_vert, sizeof world_near_lit_vert},
        {s.lit + kNearLitTerrainVert, Vertex, world_near_lit_terrain_vert, sizeof world_near_lit_terrain_vert},
        {s.lit + kNearLitStandInVert, Vertex, world_near_lit_stand_in_vert, sizeof world_near_lit_stand_in_vert},
        {s.lit + kLitWorldFrag, Fragment, world_lit_frag, sizeof world_lit_frag},
        {s.lit + kLitWorldCutoutFrag, Fragment, world_lit_cutout_frag, sizeof world_lit_cutout_frag},
        {s.lit + kLitWorldFringeFrag, Fragment, world_lit_fringe_frag, sizeof world_lit_fringe_frag},
        {s.lit + kLitObjectVert, Vertex, object_lit_vert, sizeof object_lit_vert},
        {s.lit + kLitObjectFrag, Fragment, world_lit_object_frag, sizeof world_lit_object_frag},
        {s.lit + kLitObjectCutoutFrag, Fragment, world_lit_object_cutout_frag, sizeof world_lit_object_cutout_frag},
        {s.lit + kLitObjectFringeFrag, Fragment, world_lit_object_fringe_frag, sizeof world_lit_object_fringe_frag},
        {s.cast + kCastTerrainVert, Vertex, world_terrain_cast_vert, sizeof world_terrain_cast_vert},
        {s.cast + kCastFrag, Fragment, cast_frag, sizeof cast_frag},
        {s.cast + kCastCutoutFrag, Fragment, cast_cutout_frag, sizeof cast_cutout_frag},
        {s.cast + kCastKeptFrag, Fragment, cast_kept_frag, sizeof cast_kept_frag},
        {s.shadow + kShadowVert, Vertex, shadow_vert, sizeof shadow_vert},
        {s.shadow + kShadowCoverVert, Vertex, shadow_cover_vert, sizeof shadow_cover_vert},
        {s.shadow + kShadowFrag, Fragment, shadow_frag, sizeof shadow_frag},
        {s.sky + kSkyVert, Vertex, sky_vert, sizeof sky_vert},
        {s.sky + kSkySpriteVert, Vertex, sky_sprite_vert, sizeof sky_sprite_vert},
        {s.sky + kSkyFrag, Fragment, sky_frag, sizeof sky_frag},
        {s.sky + kSkySpriteFrag, Fragment, sky_sprite_frag, sizeof sky_sprite_frag},
        {s.effect + kEffectVert, Vertex, effect_vert, sizeof effect_vert},
        {s.effect + kEffectFrag, Fragment, effect_frag, sizeof effect_frag},
        {s.surface + kSurfaceVert, Vertex, surface_vert, sizeof surface_vert},
        {s.surface + kSurfaceFrag, Fragment, surface_frag, sizeof surface_frag},
        {s.surface + kSurfaceLayersVert, Vertex, surface_layers_vert, sizeof surface_layers_vert},
        {s.surface + kSurfaceLayersFrag, Fragment, surface_layers_frag, sizeof surface_layers_frag},
        {s.movie + kMovieVert, Vertex, movie_vert, sizeof movie_vert},
        {s.movie + kMovieConvert, Fragment, movie_convert_frag, sizeof movie_convert_frag},
        {s.movie + kMovieFrag, Fragment, movie_frag, sizeof movie_frag},
        {s.ui + kUiVert, Vertex, ui_vert, sizeof ui_vert},
        {s.ui + kUiFrag, Fragment, ui_frag, sizeof ui_frag},
        {s.object, Vertex, object_vert, sizeof object_vert},
        {s.shine + kShineVert, Vertex, world_shine_vert, sizeof world_shine_vert},
        {s.shine + kNearShineVert, Vertex, world_near_shine_vert, sizeof world_near_shine_vert},
        {s.shine + kShineFrag, Fragment, shine_frag, sizeof shine_frag},
    };
}

}  // namespace rac::scene

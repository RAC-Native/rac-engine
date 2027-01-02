// rac/scene/world_renderer.h: the world drawn natively on rac::gpu::Device (docs/native-engine.md, N2). A level's vertices,
// indices, placements and colours go to the GPU once, at its load; a frame sends only the colours and the places that changed and, for each thing
// the view draws (world_cull.h), 28 bytes. Same mesh, same draw: its instances go together.
//
// The caller owns the rendering: between Device::begin_rendering and end_rendering, its viewport set, its depth cleared to 0 (the
// depth is reversed: 1 at the near plane, 0 at infinity, so far things keep their precision). One thread, the device's.
#pragma once

#include <rac/facade/gpu_device.h>
#include <rac/scene/world_cull.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rac::scene {

struct Vertex {
    Vec3 pos;
    Vec3 morph;                 // what the next detail's shape adds to pos
    float u = 0, v = 0;
    // from its instance's first colour: vertex_colours(its own, the two whose mean it morphs to), or vertex_colour(its own, that stays)
    std::uint32_t colours = 0;
    std::uint32_t layer = 0;    // of its range's texture array, in kLayerBits; over them how its place in it moves (moved_layer)
};
static_assert(sizeof(Vertex) == 40);
// The ground's. A vertex a coarser detail lacks goes, over the depths of WorldClass::lod, to the middle of two it has (which may
// be on their way themselves), so that a chunk's details, and its neighbours at another detail, join without a crack
struct TerrainVertex {
    Vec3 pos;
    float u = 0, v = 0;
    std::uint32_t colour = 0;      // from its instance's first
    std::uint32_t layer = 0;
    std::uint32_t detail = 2;      // the coarsest detail that has it: 2 stays, 1 goes over lod[1] .. lod[2], 0 over lod[0] .. lod[1]
    std::uint32_t parents[2] = {}; // in WorldMeshes::terrain; of a coarser detail than its own
};
static_assert(sizeof(TerrainVertex) == 40);
constexpr std::uint32_t vertex_colours(std::uint32_t own, std::uint32_t a, std::uint32_t b) { return own | a << 10 | b << 20; }  // (each under 1024)
constexpr std::uint32_t vertex_colour(std::uint32_t own) { return own | 1u << 31; }  // (under 2^31)

enum class Surface : std::uint8_t {
    Opaque,
    Cutout,  // its texture's opaque pixels cover, the others are only mixed with what is behind (WorldMeshes::cutout)
    Blend,   // mixed with what is behind, drawn after the others
    Add,     // Range::adds of its light added to what covers behind it; Range::hides (the world's alone)
};
// Triangles of one mesh drawn with one state: every texture of one size is a layer of one array, so a mesh has few of them
struct Range {
    std::uint32_t first_index = 0, index_count = 0;
    std::int32_t vertex_base = 0;
    std::uint16_t texture = 0;  // in WorldMeshes::textures
    Surface surface = Surface::Opaque;
    bool two_sided = true;
    float adds = 1;  // (Surface::Add; under 0: as much as its alpha says)
    bool hides = true;  // (Surface::Add: what is drawn after it and is farther stays unseen)
};
// Some of a range's triangles, or others in their place (its plainer shapes', world_steps.h)
struct IndexRange {
    std::uint32_t first_index = 0, index_count = 0;
};
struct Mesh {  // the ranges of each Part (an empty one is not drawn)
    struct Span {
        std::uint32_t first = 0, count = 0;
    } part[4];
};
// What a thing mirrors: a second picture, its light added over a range of the thing's that covers, as much as that one's texture and
// colours leave in the alpha (or evenly). Where in the picture: by the normal and the eye
enum class Mirror : std::uint8_t {
    Facing,   // the way from the eye to the thing's place, turned back by the normal: across and down the view (RAC3, Deadlocked)
    Round,    // the way from the eye to the vertex, in the thing's own axes: the whole sphere in a disc (RAC3)
    Normals,  // the normal itself, across and down the view (RAC2): x ShineRange::scale, + offset
    Moving,   // a place of its own (ShineVertex::normal: u and v in 4096ths of 16 bits each, with a sign), moved as its layer says
};
// A place in a texture that moves: by the `matrix`th of the matrices the table of colours starts with, 16 floats each, as the games keep
// them: u x the first row + v x the second + the last. They change as colours do (Relit)
constexpr std::uint32_t kLayerBits = 11;
constexpr std::uint32_t moved_layer(std::uint32_t layer, std::uint32_t matrix) { return layer | (matrix + 1) << kLayerBits; }
struct ShineVertex {  // (pos, morph and the colours exactly its range's: it is drawn at the same depth)
    Vec3 pos;
    Vec3 morph;
    float u = 0, v = 0;
    std::uint32_t colours = 0;
    std::uint32_t layer = 0;
    std::uint32_t normal = 0;  // x and y in 1024ths of 11 bits each, z in 512ths of 10, all with a sign
    std::uint32_t tint = 0x80808080;  // the picture's (R G B, 0x80 = 1.0)
};
static_assert(sizeof(ShineVertex) == 48);
struct ShineRange {
    std::uint32_t first_index = 0, index_count = 0;
    std::uint16_t texture = 0, picture = 0;  // in WorldMeshes::textures; the picture's has one layer
    Mirror mirror = Mirror::Facing;
    bool two_sided = true;
    float even = -1;                  // how much is added; under 0: by the alpha
    float scale = 0.3f, offset = 0.5f;  // (Facing, Normals)
    bool replaces = false;            // put in place of the thing's own light, not added to it
};
// A far shrub's picture (Part::Far of its mesh): its vertices' x goes away from the eye, y across, z up (the world's z), from the
// instance's place. All its colours are one
struct StandIn {
    float width = 1, height = 1;  // what y and z are multiplied by
    std::uint32_t colour = 0x80808080;
    std::uint32_t local = 0;  // place Vertex::morph in the instance basis instead of facing the eye
};
inline constexpr std::uint32_t kNoGlow = 1u << 20;
struct Texture {
    const gpu::Image* image = nullptr;  // an array of layers, ready to be sampled (Device::sample); the caller's, kept while loaded
    gpu::Sampler sampler;
    std::uint32_t first_glow = kNoGlow;  // where its layers start among the frame's glows (set_light)
};
struct WorldMeshes {
    std::span<const Vertex> vertices;
    std::span<const TerrainVertex> terrain;  // (the terrain's ranges index these)
    std::span<const std::uint32_t> indices;
    std::span<const Range> ranges;
    std::span<const Mesh> meshes;       // WorldClass::mesh (the terrain's: + the chunk)
    std::span<const Texture> textures;
    std::span<const StandIn> stand_ins;      // by instance (may stop short: the others as they are)
    std::span<const std::uint32_t> colours;  // the level's table (R G B A, 0x80 = 1.0)
    std::span<const ShineVertex> shine_vertices = {};  // what mirrors (set_shine; these may all be empty)
    std::span<const std::uint32_t> shine_indices = {};
    std::span<const ShineRange> shine_ranges = {};
    std::span<const Mesh> shines = {};  // by mesh (may stop short), each detail's in shine_ranges
    float cutout = 0.75f;  // the opacity from which a cutout's pixel covers (WorldClass::cutout: a class's own)
    std::span<const std::uint32_t> step_indices = {};  // the plainer shapes (world_steps; these may be empty: WorldClass::steps are not read)
    std::span<const IndexRange> step_ranges = {};       // kWorldSteps for each range
};

// The shaders this renderer needs in the device's table, from `first` on (its ids are the caller's to place)
enum WorldShader : std::uint32_t {
    kWorldVert,        // world.vert
    kWorldFrag,        // world.frag, OBJECT (the three unlit shaders ObjectRenderer uses)
    kWorldCutoutFrag,  // world.frag, OBJECT CUTOUT
    kWorldFringeFrag,  // world.frag, OBJECT FRINGE
    kTerrainVert,      // world.vert, TERRAIN
    kStandInVert,      // world.vert, STAND_IN
    kAffineFrag,       // world.frag
    kAffineCutoutFrag,
    kAffineFringeFrag,
    kNearWorldVert,    // NEAR, in the same order as the CUT and LIT sets below
    kNearTerrainVert,
    kNearStandInVert,
    kWorldShaders
};

// The shaders a view with a cut needs besides (View::cut), from an id of the caller's on. All are compiled with CUT
enum CutShader : std::uint32_t {
    kCutWorldVert,    // world.vert
    kCutTerrainVert,  // world.vert, TERRAIN
    kCutStandInVert,  // world.vert, STAND_IN
    kCutObjectVert,   // object.vert
    kNearCutWorldVert,
    kNearCutTerrainVert,
    kNearCutStandInVert,
    kCutShaders
};

// What mirrors needs besides, from an id of the caller's on
enum ShineShader : std::uint32_t {
    kShineVert,  // world.vert, SHINE
    kShineFrag,  // shine.frag
    kNearShineVert,
    kShineShaders
};

class WorldRenderer {
public:
    struct Stats {
        std::uint32_t draws = 0, instances = 0, not_drawn = 0;
        std::uint32_t still = 0;  // of the draws (set_still)
        std::uint64_t triangles = 0;
        std::uint64_t terrain_triangles = 0, still_triangles = 0;  // of them
    };
    WorldRenderer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~WorldRenderer();
    WorldRenderer(const WorldRenderer&) = delete;
    WorldRenderer& operator=(const WorldRenderer&) = delete;

    // The level's buffers, in place of the ones before (it waits for the GPU). `level`'s spans are read during the call, and its
    // classes by draw: kept by the caller. False: the device gave no memory
    bool load(const WorldLevel& level, const WorldMeshes& meshes, std::string& error);
    // Before a frame's draws, its slot already waited for (Device::wait_slot)
    void begin_frame(int slot, std::span<const Relit> relit, const Wind& wind = {}, std::span<const Moved> moved = {});
    // begin_frame's part that is the CPU's alone (what changed, kept until every slot's copy of the level has it), for a caller that works a
    // frame out on another thread before it is drawn: change and prepare there, then begin_frame (the same wind, nothing else) and draw.
    // Never beside another call of this renderer
    void change(std::span<const Relit> relit, const Wind& wind = {}, std::span<const Moved> moved = {});
    // This frame's sun, until the next begin_frame; `lit`: where the device's table has LitShader's (light.h); `cascades`: the image of
    // SunLight::cascades (ImageKind::DepthLayers, ready to be sampled). Not given, or not on: the same pipelines and pixels as ever
    // `points`: `glows`: what shines by itself, by Texture::first_glow; the frame's point lights
    void set_light(const SunLight& sun, gpu::ShaderId lit, const gpu::Image* cascades = nullptr, std::span<const PointLight> points = {},
                   std::span<const Glow> glows = {},
                   std::span<const std::uint32_t> range_glows = {});  // optional first_glow by range for arrays shared by classes
    // Where the device's table has CutShader's: once, before the first view with a cut
    void set_cut(gpu::ShaderId cut);
    // Where the device's table has ShineShader's: once. Without it nothing mirrors. (Nor in a view with a cut)
    void set_shine(gpu::ShaderId shine);
    // Where the device's table has a shader for world_still.h's vertices (GX2's world.vert, STILL): once, before load, which then makes them too:
    // the groups that morph nowhere are drawn from those. Without it every one as ever. (Nor the lit ones, nor in a view with a cut)
    void set_still(gpu::ShaderId still);
    // The level's plainer shapes, worked out after it was loaded (world_steps.h; load's own are WorldMeshes::step_*): an index buffer, this renderer's from here on, and in
    // it kWorldSteps for each range. `still`: from the small vertices (StillMeshes::steps). Before the classes name them (WorldClass::steps)
    void set_steps(gpu::Buffer* indices, std::vector<IndexRange> ranges, bool still);
    // What `list` holds (cull_world of the loaded level and this view). Once per view of the frame. False: out of memory, or a view
    // with a cut without its shaders
    // `between`: after what covers and before what mixes with what is behind it (the sky's place: rac/scene/sky_renderer.h)
    // `seen`: what prepare made of this view and this list; none, or not as long as the list: made here
    bool draw(const View& view, const DrawList& list, const std::function<bool()>& between = {}, std::span<const std::uint32_t> seen = {});
    // draw()'s first part, what the GPU is told of each thing of `list`: kSeenWords words each
    static constexpr std::size_t kSeenWords = 6;
    void prepare(const View& view, const DrawList& list, std::vector<std::uint32_t>& seen) const;
    // For a GPU whose time is its pixels': `list`'s order for what covers (DrawList::covering), from the nearest on, so that what hides the
    // rest comes first. In bands of depth, in each the things before the ground they stand on. What mixes keeps its order, and where two
    // surfaces are at the very same depth another one wins. After cull_world and what takes items out of its list (keep_items), before
    // prepare: a group's items are put in order too, where all of its surfaces cover
    void near_first(const View& view, DrawList& list) const;
    // What `list` holds (cull_casters') into a map of the sun's: depths alone, nearer is less, inside a rendering without colours
    // (Device::begin_depth, or one joined); `cast`: where the device's table has CastShader's (cast.h). False: out of memory
    bool cast(const CastView& map, const View& view, const DrawList& list, gpu::ShaderId cast);
    const Stats& stats() const;  // since begin_frame

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace rac::scene

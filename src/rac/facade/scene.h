// rac/facade/scene.h: what a game hands the engine's native renderers (docs/native-engine.md, N1). Plain host data in world
// units and IEEE floats: no PS2 address, packet, register or fixed-point number. The game fills it (from its records, whatever
// they are today); the engine reads it and never writes it back, so a frame's scene can be read by any thread, drawn once per
// view (split screen: one scene, several views), saved and compared without the game.
//
// First version: the views, the world (terrain, ties, shrubs) and the objects (mobys). Sky, water, shadows and effects come with
// N4, the UI with N5.
//
// Two lifetimes: WorldLevel is fixed from a level's load to its end (its geometry and tables go to GPU buffers once); Frame is
// one simulated frame's. Every span points into memory its giver keeps unchanged until the renderer is done with that frame.
#pragma once

#include <rac/core/views.h>

#include <cstdint>
#include <span>

namespace rac::scene {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
// A placement: world = x * ax + y * ay + z * az + pos (the axes carry the scale)
struct Placement {
    Vec3 ax{1, 0, 0}, ay{0, 1, 0}, az{0, 0, 1}, pos;
};
struct Sphere {
    Vec3 centre;
    float radius = 0;
};

// ---- a view ----
// The camera as it is drawn: the tangents are the real picture's (any aspect, any field of view), so whatever is decided from a
// view is right for its sides too; there is no 4:3 view to widen afterwards.
struct View {
    ViewId id{};
    Vec3 eye;
    Vec3 right{1, 0, 0}, up{0, 1, 0}, forward{0, 0, 1};  // unit, at right angles
    float tan_x = 1.0f, tan_y = 0.75f;                    // half the picture's width and height at depth 1
    float near_z = 0.1f;
    // what the depth buffer holds. The renderers' own: reversed, near_z / depth (1 at the near plane, 0 at infinity; far is 0).
    // not reversed: scale + offset / depth, nearer is less, for a picture that shares its depth with another renderer's
    struct Depth {
        bool reversed = true;
        float scale = 0, offset = 0;
        bool affine_reversed = false;  // use scale + offset / depth also with reversed comparisons (GS Z / 2^32)
    } depth;
    bool rows_up = false;  // the picture's first row is its lowest (the same: another renderer's)
    // the player's options: 1 the original's distances; 0: no limit
    float draw_distance = 1.0f;
    float lod_distance = 1.0f;
    // how far from its own a thing's shape may be, for each unit of depth (half a pixel: tan_x / the picture's width): it is drawn in the plainest of its class's that
    // is no farther (WorldClass::steps). 0: always its own
    float detail_error = 0;
    // the zones seen from here (the level's own visibility), a byte of 8 groups each; empty: all of them
    std::span<const std::uint8_t> zones;
    // the fog: how much of a thing's own colour is left, falling in a line from fog_near to fog_far (1, 1: no fog)
    Vec3 fog_colour;
    float fog_near = 0, fog_far = 1;     // depths
    float fog_near_clear = 1, fog_far_clear = 1;
    // a picture that another one uses (a mirror's, a cube map's face), cleared to nothing:
    bool plain = false;   // in the level's and the objects' own colours, whatever the frame's light (set_light)
    bool covers = false;  // its alpha says where something was drawn, what mixes with nothing behind it by how much it is there
    // nothing is drawn where dot(normal, point) < from: what is under the water. Plain with it, and the renderers need CutShader's
    struct Cut {
        bool on = false;
        Vec3 normal{0, 0, 1};
        float from = 0;
    } cut;
    bool preserve_alpha = false;  // world and object draws on a target whose alpha belongs to a later pass
};

// ---- the world, fixed for a level ----
enum class WorldKind : std::uint8_t {
    Tie,    // three details, the first two morphing into the next
    Shrub,  // one detail, faded out at its draw distance; may have a flat stand-in for far away
    Terrain,  // the ground's chunks: each instance its own mesh, three details, its vertices morphing one by one with their depth
};
struct Box {
    Vec3 corner[8];
};
// The plainer shapes of a class (WorldSteps): the first one's error is at most kWorldStep of the radius of the thing's bounds, each next one's twice that
constexpr std::uint32_t kWorldSteps = 8;
constexpr float kWorldStep = 1.0f / 128;
struct WorldClass {
    WorldKind kind = WorldKind::Tie;
    bool hidden = false;
    std::uint8_t sway = 0;               // 0 still; 1 stiff (Wind::stiff of it); 2 loose, its flutter twice as fast
    bool has_far = false;                // (Shrub) a far stand-in exists
    std::uint32_t first_instance = 0, instance_count = 0;  // its instances, one after another in WorldLevel::instances
    float max_distance = 3.0e38f;        // no instance is drawn farther, whatever its own distance
    // (Tie) depth up to which detail 0 is plain, 0 morphs into 1, 1 morphs into 2; beyond the last: detail 2.
    // (Terrain) depth up to which a vertex is detail 0's plain, 0 morphs into 1, 1's; beyond the last: detail 2's
    float lod[3] = {};
    Box box;                             // (Tie) its bounds' corners, in its own space
    std::uint32_t first_box = 0;         // (Terrain) its chunks' boxes, in the world: WorldLevel::boxes from here on
    std::uint32_t mesh = 0;              // the renderer's, from the level's load (Terrain: its first chunk's)
    float cutout = 0;                    // the opacity from which its cutouts' pixels cover; 0: the level's (WorldMeshes::cutout)
    std::uint8_t steps[kWorldSteps] = {};  // (Tie, Shrub) the shape drawn where each step's error is allowed (View::detail_error): 0 its own, n the n'th plainer
};
// What the decision reads of an instance: 32 bytes, apart from its placement
struct WorldInstance {
    Sphere bounds;                       // in the world
    float distance = 0;                  // its draw distance
    float far_switch = 0;                // (Shrub with has_far) the depth where the stand-in starts to replace it; 0: always it.
                                         // (Terrain) not 0: drawn in detail 2 whatever its depth, in detail 0 where the near plane
                                         // or the GS's drawing area (four times the picture) cuts its box
    std::uint8_t zone = 0, zone_groups = 0xff;  // seen when View::zones[zone] has one of the groups; none of its own: hidden (a level's
                                         // scripts do it one by one), it neither shows nor casts
    std::uint16_t phase = 0;             // (its class sways) its own, so that no two move together: 0 .. 511
    std::uint32_t colours = 0;           // its first colour in the level's table (kept on the GPU; Frame::relit says what changed)
};
static_assert(sizeof(WorldInstance) == 32);
struct WorldLevel {
    std::span<const WorldClass> classes;
    std::span<const WorldInstance> instances;
    std::span<const Placement> placements;  // as many as instances (Terrain: not read, its meshes are in the world)
    std::span<const Box> boxes;             // the terrain's chunks'
    std::uint32_t generation = 0;           // another number for another level: the renderer loads its buffers again
};

// ---- one frame ----
// The wind leans what sways along the ground by so much a unit of height: two gusts over each other lean it one way, a flutter turns
// round it. It fades out with the square of the distance
struct Wind {
    float time = 0;                  // in 60ths of a second (any fraction: the swing is smooth at every frame rate)
    float lean = 0;                  // the gusts' strength
    float gusts = 0;                 // how much of it comes and goes: 0 steady, 1 all of it
    float gust_x = 0, gust_y = 0;    // where the gusts lean to
    float flutter = 0;               // with +sin, +cos: x = cos(b)·flutter, y = sin(b/2)·flutter. The PS2 games' cull reads a table of
                                     // -127·sin (scratchpad 0x3d00), so a game passes its own flutter negated (RAC2: -f(0x3e04)); the
                                     // gusts are a product of two sines and keep their sign
    float stiff = 1;                 // what a class of sway 1 takes of it all
    float reach = 0;                 // beyond this distance nothing moves
};
struct Relit {  // colours the game changed since the last frame (first: in the level's table)
    std::uint32_t first = 0;
    std::span<const std::uint32_t> rgba;
};
struct Moved {  // an instance of the level that the game put elsewhere since the last frame, and stays there
    std::uint32_t instance = 0;
    Placement at;
    Sphere bounds;
};
struct Light {
    Vec3 to_light, colour;  // in the world, unit; 1: the surface's own colour
    float wrap = 0;         // how much of it reaches the faces turned away from it: 0 none, 1 as those that face it
};
enum ObjectFlag : std::uint16_t {
    kObjectTranslucent = 1,  // drawn after the opaque ones, far to near (as one whose opacity is under 1)
    kObjectAlphaTest = 2,
    kObjectShadow = 4,       // casts the game's own shadow
    kObjectReflective = 8,   // its reflecting parts use the level's reflection texture
    kObjectHidesNothing = 16,  // mixed with what is behind, it leaves the depths alone: what is drawn after it inside it is seen too
    // drawn as kObjectTranslucent, its ranges one after another, each covering and mixing before the next: one that covers hides what
    // an earlier one mixed there, even nearer (a lamp's glass over its beam)
    kObjectInOrder = 32,
};
struct Object {
    std::uint64_t key = 0;   // the same object has the same key from frame to frame (motion between frames, comparisons, online)
    std::uint32_t model = 0;
    std::uint32_t first_joint = 0;   // in Frame::joints
    std::uint16_t joint_count = 0;   // 0: rigid
    std::uint16_t flags = 0;
    Placement place;
    Sphere bounds;                   // in the world, around the pose
    float distance = 3.0e38f;        // its draw distance
    float far_model = 3.0e38f;       // the depth past which its simpler mesh is drawn
    std::uint32_t tint = 0x80808080u;  // R G B A, 0x80 = 1.0: the colour of its model's tinted parts, in place of theirs and the light's
    float opacity = 1;
    float covers_from = 1.0f / 16;   // fading: its pixels, their textures' opacity and its own together, hide the rest of it from here on
    Light lights[3];                 // the first: the key light, which a shadow of SunLight's hides
    Vec3 ambient{1, 1, 1};
    std::uint8_t views = 0xff;       // a bit per ViewId: drawn there
};
// The sky, round the eye wherever it goes: its parts one over the other in their order, farther than everything
struct SkySprite {        // a star: a square that faces the view, its light added to what is behind
    Vec3 to;              // where it is from the eye, in any unit,
    float size = 0;       // half its diagonal in the same unit
    float turn = 0;       // radians
    std::uint32_t rgba = 0x80808080u;  // 0x80 = 1.0
    std::int32_t texture = -1;         // the renderer's, from the level's load; -1: none
};
struct SkyPart {
    std::int32_t shell = -1;  // the renderer's, from the level's load; -1: the stars, all of them
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};  // how it is turned: the world's directions of its own axes
};
struct Sky {
    std::span<const SkyPart> parts;
    std::span<const SkySprite> sprites;
};
// The game's own shadows, as volumes: each reaches from its caster through what it falls on, and what lies inside is darkened.
// Triangles in the world, three points each: `front` where the frame's view goes into a volume, `back` where it comes out (the
// game's own choice for each face, whatever its winding)
struct Shadows {
    std::span<const Vec3> front, back;
    Vec3 colour;         // what a pixel in the shadow goes towards,
    float strength = 0;  // by how much of the way
};
// A flat thing in the world, drawn over what is there and hidden by what is nearer: a puff of smoke, a spark, a beam, a trail, a glow
struct EffectQuad {
    enum class Shape : std::uint8_t {
        Flat,    // its corners where they are
        Facing,  // turned to the view: a corner's x to its right, y up
        Line,    // from corner 0 to corner 1, as thick on the screen at any depth
        Ribbon,  // from corner 0 to corner 1, its flat side turned to the eye
    };
    Vec3 at;         // its middle, whose depth fades it
    Vec3 corner[4];  // from there; the triangles are 0 1 2 and 2 1 3
    std::uint32_t rgba[4] = {0x80808080u, 0x80808080u, 0x80808080u, 0x80808080u};  // the corners' (Line, Ribbon: the two ends'), 0x80 = 1.0
    float uv[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    std::int32_t texture = -1;  // the renderer's; -1: none
    Shape shape = Shape::Flat;
    bool adds = false;          // its light is added to what is behind; else it covers as much as its alpha says
    float fade_near = -1.0e30f, fade_in = 0;  // nothing up to this depth, all of it so much farther
    float fade_far = 1.0e30f, fade_out = 0;   // nothing from this depth, all of it so much nearer
    float nearest = -1.0e30f;                 // not drawn at all nearer than this
    float ease = 0;                           // Facing: at a depth z, z / (z + ease) of its size: one does not fill the view
    float width = 0;                          // Line: a part of half the view's height, to each side. Ribbon: to each side, in the world
    float width_end = 0;                      // Ribbon: at corner 1
    float clear = 1;                          // what the fog leaves of its colour; the rest is the view's fog_colour
};
// Seas, lava, flows, glows lying on the ground: triangles the game moves every frame, in the world
struct SurfaceVertex {
    Vec3 at;
    float uv[2] = {};
    std::uint32_t rgba = 0x80808080u;  // 0x80 = 1.0
    float clear = 1;                   // what the fog leaves of its colour, before the batch's clear_least and clear_most
    std::uint32_t layers = 0;          // SurfaceBatch::Layers' colour here
};
static_assert(sizeof(SurfaceVertex) == 32);
struct SurfaceBatch {
    enum class Mix : std::uint8_t {
        Solid,   // hides what is behind
        Covers,  // as much as its alpha says
        Adds,    // its light added to what is behind
        Takes,   // its light taken from what is behind
    };
    std::uint32_t first = 0, count = 0;  // vertices, three a triangle
    std::int32_t texture = -1;           // the renderer's; -1: none
    std::int32_t next = -1;              // another of the same image it turns into,
    float turned = 0;                    // this much of the way
    Mix mix = Mix::Covers;
    bool writes_depth = false;
    float depth_cut = 0;  // the depth written only where the alpha is this much
    bool texture_alpha = true;  // false: the alpha is the vertices' alone
    float opacity = -1;         // from 0: the alpha, whatever the vertices and the texture say
    float cut = 0;              // nothing drawn where the alpha is less
    Vec3 fog_colour;
    float clear_least = 0, clear_most = 1;
    // Pictures that move over the surface's colour, which then has none of its own (lava, sludge): `texture`, two or four times, each in its
    // own place and size. A pair of them is a light: the second's colour, as much of it as the first's alpha says. Only Solid and Covers
    struct Layers {
        std::uint32_t pairs = 0;  // 0: none; at most 2
        float at[4][2] = {};
        float scale[4] = {1, 1, 1, 1};  // u, v: the vertex's by this, and from `at` on
        bool takes = false;             // what is there goes away from the light, instead of getting it: + (what is there - light) * how much
    } layers;
};
// ---- the interface: HUD, menus, text ----
// Triangles on a sheet of the interface's own units (width x height of them, x to the right, y down), which is as high as the view and
// keeps its shape in the middle of it whatever the view's. A view narrower than the sheet shows all of it, less high.
struct UiVertex {
    float at[2] = {};
    float uv[2] = {};
    float cell[4] = {0, 0, -1, -1};    // the texture is read between these u, v and u, v alone (a glyph in its page); the first more than the second: anywhere
    std::uint32_t rgba = 0x80808080u;  // 0x80 = 1.0
    float depth = 0;                   // what the depth buffer would hold there (UiBatch::tests_depth, writes_depth)
    float over = 1;                    // one over its distance: a triangle whose three are not the same has its texture in perspective
};
static_assert(sizeof(UiVertex) == 44);
struct UiBatch {
    enum class Mix : std::uint8_t { Solid, Covers, Adds, Takes };  // (SurfaceBatch's)
    enum class Side : std::uint8_t {
        Middle,       // where the sheet is
        Left, Right,  // as far towards the view's side as UiDrawList::spread says
        Fill,         // the sheet's sides at the view's: a fade, a background
    };
    std::uint32_t first = 0, count = 0;  // vertices, three a triangle
    std::int32_t texture = -1;           // the renderer's; -1: none
    Mix mix = Mix::Covers;
    Side side = Side::Middle;
    bool texture_colour = true;  // false: the colour is the vertices' alone,
    bool texture_alpha = true;   // and the alpha
    bool vertex_colour = true;   // false: the colour is the texture's as it is
    float cut = 0;               // nothing drawn where the alpha is less
    // among what is in the picture already (a mark over a thing in the world): hidden by what is nearer, hiding what comes after
    bool tests_depth = false, writes_depth = false;
    bool nearer_alone = false;   // what is as near hides it too
    float depth_cut = 0;         // the depth written only where the alpha is this much (the colour wherever `cut` lets it)
    float opacity = -1;          // from 0: how much of it there is, whatever the vertices and the texture say (the cuts go by theirs)
    float clip[4] = {-1.0e30f, -1.0e30f, 1.0e30f, 1.0e30f};  // x, y to x, y on the sheet, moved as the batch is
};
struct UiDrawList {
    float width = 640, height = 480;
    float shape = 4.0f / 3.0f;  // the sheet's width over its height, as it is seen
    float spread = 0;           // 0 .. 1 of the way from the sheet's sides to the view's
    bool rows_up = false;       // the target's first row is the picture's lowest (as View's)
    bool reversed_depth = true; // nearer is more (as View::depth)
    std::span<const UiVertex> vertices;
    std::span<const UiBatch> batches;  // in their order: the first are behind
};

// The enhanced lighting's sun. A level's colours hold its key light already (where each face is turned to, never what is in the way):
// its share is taken off them and given back from where the sun is, as far as it is seen. Colours: 1 is the surface's own, as Light's
struct SunLight {
    bool on = false;     // false: the original's lighting, nothing below is read
    Vec3 to_sun{0, 0, 1}, to_key{0, 0, 1};  // unit, in the world; the same unless the game moves its sun
    Vec3 key_colour;     // (the objects have theirs, Object::lights: this is their materials' highlight)
    float key_away = 0;  // how much of it the colours lack on the faces turned away from it: 0 nothing, 1 as much as those that face it have
    float weight = 0;    // 0: the colours as they are (inside, at night) .. 1
    float strength = 0;  // how much of the sun its shadows hide: 0 .. 1
    // the maps of what the sun meets first, the nearest to the eye first, each a layer of the image the renderer is given
    struct Cascade {
        float to_map[16] = {};  // the world to it, column by column: x, y 0 .. 1 and the depth, 0 towards the sun .. 1
        float texel = 0;        // how much of the world one of its texels is
        float part = 1;         // how much of the image's side it fills, from 0, 0
    } cascades[3];
    std::uint32_t cascade_count = 0;  // 0: nothing hides it
    Vec3 sky{0.52f, 0.58f, 0.68f};    // what a Material mirrors: above; 1 is white
    float clock = 0;                  // seconds, those that move
};

// A map of what the sun meets first, as it is drawn: a box of the world, seen from the sun
struct CastView {
    Vec3 at;                                      // the middle of what the map is for
    Vec3 right{1, 0, 0}, up{0, 1, 0}, to_sun{0, 0, 1};  // unit, at right angles
    float side = 1;                               // half the box's
    float towards = 0, away = 0;                  // from `at`: how far to the sun what casts is looked for (there its depth is 0), and past it (1)
    bool rows_up = false;                         // the map's first row is the lowest
};

// A light of the enhanced lighting, pixel by pixel: it falls off in a line to nothing at `radius`, and adds half its colour to what faces
// it close by. No shadows of its own. The level's colours must not carry it too
struct PointLight {
    Vec3 at;
    float radius = 0;
    Vec3 colour;     // 1 is the surface's own, as Light's
    float down = 0;  // 0 .. 1: how much of it is a lamp on a ceiling, a pool of light below it
    Vec3 aim{0, 0, 0};  // unit, where it shines to; none: every way
    float cone = 0;     // with an aim: the cosine of the angle where it ends
    bool on_objects = true;  // false: the objects' colours have it already, among their own lights; their materials shine of it
};
// What a texture's layer is made of, with the enhanced lighting
enum class Material : std::uint32_t {
    Plain,
    Metal,  // a: how rough, 0 a mirror .. 1 brushed; b: how much of a metal
    Wet,    // a: how wet; b: how rough
    Lava,   // a: how bright, b: how much that pulses; c: the brightness of its texture's from which it shines. It flows
    Mud,    // a: how wet; b: how much it moves
    Puddle, Water, Quicksand, Grass, Glass,  // look::material_params, preserving the original four numbers
};
// .. and whether it shines by itself: no darker than the level's own colours make it, times `strength`
struct Glow {
    float strength = 0;  // 0: it does not
    float from = 0;      // .. where its brightest channel is this much; 0: all of it
    Material material = Material::Plain;
    float a = 0, b = 0, c = 0;
};
inline constexpr std::size_t kMostPointLights = 128;  // a frame's; the others are left out, and counted

struct Frame {
    std::uint64_t number = 0;
    std::span<const View> views;
    std::span<const Object> objects;
    std::span<const Placement> joints;  // model space to posed model space
    std::span<const Relit> relit;
    std::span<const Moved> moved;
    Wind wind;
    Shadows shadows;  // (none while `sun` is on: the objects cast their own)
    SunLight sun;
    std::span<const PointLight> points;  // (these two read while `sun` is on, whatever its weight)
    std::span<const Glow> glows;         // by Texture::first_glow and the layer
    Sky sky;
    std::span<const EffectQuad> effects;  // in their order: the first are behind
    std::span<const SurfaceVertex> surface_vertices;
    std::span<const SurfaceBatch> surfaces;  // in their order
};

}  // namespace rac::scene

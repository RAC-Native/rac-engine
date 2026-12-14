// rac/scene/object_renderer.h: the objects (mobys, characters) drawn natively on rac::gpu::Device (docs/native-engine.md, N3). The
// models go to the GPU once; a frame sends each object's record (its place, lights) and its joints once, whatever the number of
// views, and the vertices are posed, placed and lit there. The objects of one model are one draw a texture, posed or not.
//
// The rendering is the caller's, as world_renderer.h says, whose pixel shaders these use too.
#pragma once

#include <rac/scene/world_renderer.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rac::scene {

// ---- which objects a view draws, and in what order (a pure function) ----
struct ObjectGroup {
    std::uint32_t model = 0;
    std::uint8_t part = 0;       // its mesh's: 0 the near one, 1 the far one
    bool mixed = false;          // mixed with what is behind: one object, after every other group (MixedOrder)
    std::uint32_t first = 0, count = 0;  // in ObjectList::items
    bool operator==(const ObjectGroup&) const = default;
};
struct ObjectList {
    std::vector<std::uint32_t> items;  // in Frame::objects; in an opaque group the nearest first
    std::vector<ObjectGroup> groups;
    std::uint32_t tested = 0;
};
// The order of the mixed ones: far to near by their centres, or as they are given. One that covers its own far side also hides what is
// drawn after it inside it: shells around one centre (an explosion's) look as the game made them only in the game's order
enum class MixedOrder : std::uint8_t { FarToNear, Given };
void cull_objects(std::span<const Object> objects, const View& view, ObjectList& out, MixedOrder mixed = MixedOrder::FarToNear);
// Those that cast into a map of the sun's, the view's and the others: each in the shape of its depth in `view`. Not one that hides nothing
void cull_casters(std::span<const Object> objects, const View& view, const CastView& map, ObjectList& out);

// ---- the models ----
struct ObjectVertex {
    Vec3 pos;
    std::uint32_t normal = 0;   // four signed bytes, 127 = 1 (the last one unused)
    float u = 0, v = 0;
    std::uint32_t colour = 0x80808080u;
    std::uint32_t joints = 0;   // three bytes, from the object's first
    std::uint32_t weights = 0;  // two of 16 bits, 65535 = 1: the second's and the third's; the first has what is left
    std::uint32_t layer = 0;    // of its range's texture array; | kTinted: Object::tint is its colour
};
static_assert(sizeof(ObjectVertex) == 40);
constexpr std::uint32_t kTinted = 0x80000000u;
struct ObjectMeshes {
    std::span<const ObjectVertex> vertices;
    std::span<const std::uint32_t> indices;
    std::span<const Range> ranges;
    std::span<const Mesh> models;        // Object::model: part 0 its mesh, 1 the one for far away (empty: the same)
    std::span<const Texture> textures;
    float cutout = 0.75f;                // as WorldMeshes::cutout
    float fading = 1.0f / 16;            // a fading object's pixels, its textures' opacity and its own together, hide the rest of it from here on
};

class ObjectRenderer {
public:
    using Stats = WorldRenderer::Stats;
    // `world`: where the device's table has WorldShader's (their pixel shaders); `vert`: object.vert
    ObjectRenderer(gpu::Device& device, gpu::ShaderId world, gpu::ShaderId vert, int slots);
    ~ObjectRenderer();
    ObjectRenderer(const ObjectRenderer&) = delete;
    ObjectRenderer& operator=(const ObjectRenderer&) = delete;

    // The models, in place of the ones before (it waits for the GPU). False: the device gave no memory
    bool load(const ObjectMeshes& meshes, std::string& error);
    // Before a frame's draws, its slot already waited for: the frame's objects and joints, kept by the caller until its last draw.
    // False: out of memory, nothing of this frame is drawn
    bool begin_frame(int slot, std::span<const Object> objects, std::span<const Placement> joints);
    // This frame's sun, which hides the objects' first lights where it is hidden, until the next begin_frame; `lit`: where the device's table has LitShader's (light.h); `cascades`: the image of
    // SunLight::cascades (ImageKind::DepthLayers, ready to be sampled). Not given, or not on: the same pipelines and pixels as ever
    // `points`: `glows`: what shines by itself, by Texture::first_glow; the frame's point lights, those not for objects left out
    void set_light(const SunLight& sun, gpu::ShaderId lit, const gpu::Image* cascades = nullptr, std::span<const PointLight> points = {},
                   std::span<const Glow> glows = {});
    // What `list` holds (cull_objects of those objects and this view), after the world. Once per view of the frame
    // `mark`: their pixels in the stencil too (kStencilMark), for what treats them apart on the finished picture, as an ambient
    // occlusion gentler on characters. The rendering has a stencil then, or nothing is drawn
    bool draw(const View& view, const ObjectList& list, bool mark = false);
    // What `list` holds (cull_casters' of those objects) into a map of the sun's, as WorldRenderer::cast
    bool cast(const CastView& map, const View& view, const ObjectList& list, gpu::ShaderId cast);
    const Stats& stats() const;  // since begin_frame

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace rac::scene

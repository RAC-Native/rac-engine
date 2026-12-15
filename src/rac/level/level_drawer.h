// rac/level/level_drawer.h: a level's model on a rac::gpu::Device: its textures as arrays, its meshes in the world's renderer. One
// thread's, the device's.
#pragma once

#include <rac/level/gc_level.h>
#include <rac/scene/world_cull.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rac::level {

// (LevelDrawer's and MobyDrawer's) `mesh`'s textures as images, filled from `staging`, which the GPU reads until the slot comes again.
// False: no memory, what was made is in both
bool upload_textures(gpu::Device& device, const MeshBuilder& mesh, const Textures& all, std::vector<gpu::Image*>& images, std::vector<gpu::Buffer*>& staging,
                     std::vector<scene::Texture>& textures);

class LevelDrawer {
public:
    // `first`: where the device's table has WorldShader's (rac/scene/shaders.h: scene_shader_ids().world); `slots`: the device's
    LevelDrawer(gpu::Device& device, gpu::ShaderId first, int slots);
    ~LevelDrawer();
    LevelDrawer(const LevelDrawer&) = delete;
    LevelDrawer& operator=(const LevelDrawer&) = delete;

    // Before a frame's draws, outside a rendering, its slot already waited for: the model, loaded if it is another than the last one, and
    // what changed of its colours and of its places since the last frame. False, once with why: the level is the game's to draw (and so until another)
    bool begin_frame(int slot, const std::shared_ptr<const LevelModel>& model, std::span<const scene::Relit> relit, const scene::Wind& wind, std::string& error,
                     std::span<const scene::Moved> moved = {});
    // Inside a rendering: cull_world's list of this model and view
    bool draw(const scene::View& view, const scene::DrawList& list, const std::function<bool()>& between = {}) { return renderer_.draw(view, list, between); }
    scene::WorldRenderer& renderer() { return renderer_; }  // its light, its cut, its maps
    const scene::WorldRenderer::Stats& stats() const { return renderer_.stats(); }

private:
    gpu::Device& device_;
    scene::WorldRenderer renderer_;
    std::shared_ptr<const LevelModel> model_, refused_;  // (the renderer reads the loaded one's classes)
    std::vector<gpu::Image*> images_;
    std::vector<std::vector<gpu::Buffer*>> staging_;  // by slot: read by the GPU until the slot comes again
    bool load(int slot, const std::shared_ptr<const LevelModel>& model, std::string& error);
    void drop_images();
};

}  // namespace rac::level

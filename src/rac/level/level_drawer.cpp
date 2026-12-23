#include <rac/level/level_drawer.h>

#include <cstring>
#include <utility>

namespace rac::level {

bool upload_textures(gpu::Device& device, const MeshBuilder& mesh, const Textures& all, std::vector<gpu::Image*>& images, std::vector<gpu::Buffer*>& staging, std::vector<scene::Texture>& textures) {
    std::vector<std::uint32_t> px;
    for (std::size_t a = 0; a < mesh.arrays.size(); ++a) {
        const MeshBuilder::Array& array = mesh.arrays[a];
        const std::uint32_t mips = MeshBuilder::mips_of(array.w, array.h), layers = static_cast<std::uint32_t>(array.layers.size());
        mesh.texels(a, all, px);
        gpu::Image* image = device.make_image(gpu::ImageKind::Texture, array.w, array.h, layers, mips);
        if (image != nullptr) images.push_back(image);
        gpu::Buffer* from = device.make_buffer(gpu::BufferKind::Staging, px.size() * 4);
        if (from != nullptr) staging.push_back(from);
        if (image == nullptr || from == nullptr) return false;
        std::memcpy(from->ptr, px.data(), px.size() * 4);
        std::uint64_t at = 0;
        for (std::uint32_t layer = 0; layer < layers; ++layer)
            for (std::uint32_t l = 0; l < mips; ++l) {
                device.upload_image(image, layer, l, from, at);
                at += std::uint64_t{4} * (array.w >> l) * (array.h >> l);
            }
        device.sample(image);
    }
    for (const MeshBuilder::Use& u : mesh.textures) {
        scene::Texture t;
        t.image = images[u.array];
        t.sampler.linear = t.sampler.mip_linear = t.sampler.anisotropic = 1;
        t.sampler.clamp_u = u.clamp & 1, t.sampler.clamp_v = u.clamp >> 1 & 1;
        textures.push_back(t);
    }
    return true;
}

LevelDrawer::LevelDrawer(gpu::Device& device, gpu::ShaderId first, int slots) : device_(device), renderer_(device, first, slots), staging_(static_cast<std::size_t>(slots)) {}
LevelDrawer::~LevelDrawer() {
    device_.wait_idle();
    drop_images();
    for (auto& s : staging_)
        for (gpu::Buffer* b : s) device_.destroy(b);
}
void LevelDrawer::drop_images() {
    for (gpu::Image* i : images_) device_.destroy(i);
    images_.clear();
}

bool LevelDrawer::load(int slot, const std::shared_ptr<const LevelModel>& model, std::string& error) {
    const LevelModel& m = *model;
    const Textures all = m.textures != nullptr ? m.textures->all() : Textures{};
    std::vector<gpu::Image*> images;
    const auto fail = [&](const char* why) {
        device_.wait_idle();
        for (gpu::Image* i : images) device_.destroy(i);
        return error = why, false;
    };
    std::vector<scene::Texture> textures;
    if (!upload_textures(device_, m.mesh, all, images, staging_[static_cast<std::size_t>(slot)], textures)) return fail("no memory for the textures");
    scene::WorldMeshes w;
    w.vertices = m.mesh.vertices, w.terrain = m.mesh.terrain, w.indices = m.mesh.indices, w.ranges = m.mesh.ranges;
    w.meshes = m.meshes, w.textures = textures, w.stand_ins = m.stand_ins, w.colours = m.colours;
    w.shine_vertices = m.mesh.shine_vertices, w.shine_indices = m.mesh.shine_indices, w.shine_ranges = m.mesh.shine_ranges, w.shines = m.shines;
    if (!renderer_.load(m.world(), w, error)) {  // (it has nothing now)
        model_ = nullptr;
        return fail("no memory for the level's buffers");
    }
    drop_images();  // (the renderer waited for the GPU)
    images_ = std::move(images);
    model_ = model;
    return true;
}

bool LevelDrawer::begin_frame(int slot, const std::shared_ptr<const LevelModel>& model, std::span<const scene::Relit> relit, const scene::Wind& wind, std::string& error,
                              std::span<const scene::Moved> moved) {
    for (gpu::Buffer* b : staging_[static_cast<std::size_t>(slot)]) device_.destroy(b);
    staging_[static_cast<std::size_t>(slot)].clear();
    if (model == nullptr || model == refused_) return error.clear(), false;
    if (model != model_ && !load(slot, model, error)) {
        refused_ = model;
        return false;
    }
    renderer_.begin_frame(slot, relit, wind, moved);
    return true;
}

}  // namespace rac::level

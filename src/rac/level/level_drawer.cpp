#include <rac/level/level_drawer.h>

#include <cstring>
#include <utility>

namespace rac::level {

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
    std::vector<std::uint32_t> px;
    for (std::size_t a = 0; a < m.mesh.arrays.size(); ++a) {
        const MeshBuilder::Array& array = m.mesh.arrays[a];
        const std::uint32_t mips = MeshBuilder::mips_of(array.w, array.h), layers = static_cast<std::uint32_t>(array.layers.size());
        m.mesh.texels(a, all, px);
        gpu::Image* image = device_.make_image(gpu::ImageKind::Texture, array.w, array.h, layers, mips);
        if (image != nullptr) images.push_back(image);
        gpu::Buffer* from = device_.make_buffer(gpu::BufferKind::Staging, px.size() * 4);
        if (from != nullptr) staging_[static_cast<std::size_t>(slot)].push_back(from);
        if (image == nullptr || from == nullptr) return fail("no memory for the textures");
        std::memcpy(from->ptr, px.data(), px.size() * 4);
        std::uint64_t at = 0;
        for (std::uint32_t layer = 0; layer < layers; ++layer)
            for (std::uint32_t l = 0; l < mips; ++l) {
                device_.upload_image(image, layer, l, from, at);
                at += std::uint64_t{4} * (array.w >> l) * (array.h >> l);
            }
        device_.sample(image);
    }
    std::vector<scene::Texture> textures;
    for (const MeshBuilder::Use& u : m.mesh.textures) {
        scene::Texture t;
        t.image = images[u.array];
        t.sampler.linear = t.sampler.mip_linear = t.sampler.anisotropic = 1;
        t.sampler.clamp_u = u.clamp & 1, t.sampler.clamp_v = u.clamp >> 1 & 1;
        textures.push_back(t);
    }
    scene::WorldMeshes w;
    w.vertices = m.mesh.vertices, w.terrain = m.mesh.terrain, w.indices = m.mesh.indices, w.ranges = m.mesh.ranges;
    w.meshes = m.meshes, w.textures = textures, w.stand_ins = m.stand_ins, w.colours = m.colours;
    if (!renderer_.load(m.world(), w, error)) {  // (it has nothing now)
        model_ = nullptr;
        return fail("no memory for the level's buffers");
    }
    drop_images();  // (the renderer waited for the GPU)
    images_ = std::move(images);
    model_ = model;
    return true;
}

bool LevelDrawer::begin_frame(int slot, const std::shared_ptr<const LevelModel>& model, std::span<const scene::Relit> relit, const scene::Wind& wind, std::string& error) {
    for (gpu::Buffer* b : staging_[static_cast<std::size_t>(slot)]) device_.destroy(b);
    staging_[static_cast<std::size_t>(slot)].clear();
    if (model == nullptr || model == refused_) return error.clear(), false;
    if (model != model_ && !load(slot, model, error)) {
        refused_ = model;
        return false;
    }
    renderer_.begin_frame(slot, relit, wind);
    return true;
}

}  // namespace rac::level

#include <rac/level/gc_mobys.h>

#include <rac/level/level_drawer.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace rac::level {

using scene::Vec3;

bool moby_sources(const formats::LevelCore& core, std::vector<MobySource>& out, std::vector<std::string>& left_out) {
    const std::size_t before = out.size();
    for (const formats::ClassRecord& r : core.moby_classes) {
        if (r.offset == 0) continue;
        MobySource s{r.id, {}, r.textures};
        std::string error;
        if (!formats::read_moby_class(core.data, r.offset, r.offset, s.shape, error)) {
            left_out.push_back("moby class " + std::to_string(r.id) + ": " + error);
            continue;
        }
        out.push_back(std::move(s));
    }
    return out.size() != before;
}

bool moby_source(std::uint32_t name, const MobyPackets& c, const Remap& textures, MobySource& out, std::string& error) {
    if (c.high == 0) return error = "no mesh of its own", false;
    // (as an armor's file: a header with the counts and the packets' table, 16 bytes a packet)
    std::vector<std::uint8_t> file(16 + 16 * c.packets.size());
    const auto put = [&](std::size_t at, auto v) { std::memcpy(file.data() + at, &v, sizeof v); };
    const auto add = [&](std::span<const std::uint8_t> bytes) {
        const auto at = static_cast<std::uint32_t>(file.size());
        file.insert(file.end(), bytes.begin(), bytes.end());
        file.resize((file.size() + 15) & ~std::size_t{15});
        return at;
    };
    put(0, c.high), put(1, c.low), put(4, std::uint32_t{16});
    std::size_t entry = 16;
    for (const std::uint8_t lod : {0, 1})
        for (const MobyPackets::Packet& p : c.packets) {
            if (p.lod != lod) continue;
            const std::uint32_t vif = add(p.vif), vertices = add(p.vertices);
            put(entry, vif), put(entry + 4, static_cast<std::uint16_t>((p.vif.size() + 15) / 16));
            put(entry + 8, vertices), put(entry + 12, static_cast<std::uint8_t>((p.vertices.size() + 15) / 16));
            entry += 16;
        }
    if (entry != 16 + 16 * (std::size_t{c.high} + c.low)) return error = "packets missing", false;
    out = {};
    if (!formats::read_moby_mesh(file, out.shape, error)) return false;
    out.name = name, out.textures = textures;
    out.shape.joints = c.joints, out.shape.scale = c.scale, out.shape.bounds = c.bounds;
    return true;
}

std::shared_ptr<const MobyModels> make_moby_models(std::span<const MobySource> sources, std::shared_ptr<const OwnTextures> textures) {
    auto made = std::make_shared<MobyModels>();
    MobyModels& m = *made;
    for (const MobySource& s : sources) m.mesh.note(s.shape, s.textures);
    Textures all{};
    if (textures != nullptr) all[kMobys] = textures->of[kMobys];
    m.mesh.arrange(all, textures ? textures->level : -1);
    for (const MobySource& s : sources) {
        MobyModels::Class c;
        c.joints = s.shape.joints;
        const std::size_t plain = m.mesh.plain;
        const auto model = [&](std::size_t detail, std::uint32_t packet) -> std::int32_t {
            scene::Mesh mesh;
            mesh.part[0] = m.mesh.moby(s.shape.details[detail], s.textures, packet);
            if (mesh.part[0].count == 0) return -1;
            m.models.push_back(mesh);
            return static_cast<std::int32_t>(m.models.size() - 1);
        };
        c.high = model(0, MeshBuilder::kAllPackets);
        c.low = model(1, MeshBuilder::kAllPackets);
        std::uint32_t pieces = 0;
        for (const formats::MobyPart& p : s.shape.details[3].parts) pieces = std::max(pieces, p.packet + 1);
        for (std::uint32_t k = 0; k < pieces; ++k) c.pieces.push_back(model(3, k));
        c.plain = m.mesh.plain != plain;
        m.classes[s.name] = std::move(c);
    }
    m.textures = std::move(textures);
    return made;
}

scene::Object moby_object(std::span<const std::uint8_t> memory, std::uint32_t at, std::int32_t model, const float light[8][4], std::span<const float> pose,
                          std::vector<scene::Placement>& joints, const MobyLayout& layout) {
    scene::Object o;
    const auto number = [&](std::uint32_t a) {
        float v = 0;
        if (std::size_t{at} + a + 4 <= memory.size()) std::memcpy(&v, &memory[at + a], 4);
        return v;
    };
    const auto three = [&](std::uint32_t a) { return Vec3{number(a), number(a + 4), number(a + 8)}; };
    const auto times = [](const Vec3& v, float k) { return Vec3{v.x * k, v.y * k, v.z * k}; };
    const auto length = [](const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
    // +0 its sphere, +0x10 where it is, +0xc0 its axes
    const Vec3 x = three(0xc0), y = three(0xd0), z = three(0xe0);
    const float unit = number(layout.scale) / 1024.0f;
    o.key = at;
    o.model = model >= 0 ? static_cast<std::uint32_t>(model) : 0;
    if (model < 0) o.views = 0;
    o.place = {times(x, unit), times(y, unit), times(z, unit), three(0x10)};
    o.bounds = scene::Sphere{times(three(0), 1.0f / 1024.0f), number(0xc) / 1024.0f};  // (the one the game looks for in its view)
    o.first_joint = static_cast<std::uint32_t>(joints.size());
    o.joint_count = static_cast<std::uint16_t>(pose.size() / 16);
    for (std::size_t j = 0; j + 16 <= pose.size(); j += 16) {
        const float* r = &pose[j];
        joints.push_back(scene::Placement{{r[0], r[1], r[2]}, {r[4], r[5], r[6]}, {r[8], r[9], r[10]}, {r[12], r[13], r[14]}});
    }
    // the skinning takes a colour from the low bits of a float: 1 of it is 128 of those of the last row's, a power of two and the colour
    const auto base = [&](std::size_t k) { return light[7][k] > 0.0f ? std::ldexp(1.0f, std::ilogb(light[7][k])) : 0.0f; };
    const auto one = [&](std::size_t k) { return base(k) > 0.0f ? 128.0f * std::ldexp(base(k), -23) : 1.0f; };
    const auto own = [&](std::size_t k) { return (light[7][k] - base(k)) / one(k); };
    o.ambient = {own(0), own(1), own(2)};
    o.opacity = std::min(own(3), 1.0f);
    const auto unit_of = [&](const Vec3& v) {
        const float n = length(v);
        return n > 0.0f ? times(v, 1.0f / n) : Vec3{};
    };
    const Vec3 ax = unit_of(x), ay = unit_of(y), az = unit_of(z);
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 l{light[0][i], light[1][i], light[2][i]};
        const float n = length(l);
        o.lights[i].to_light = unit_of({ax.x * l.x + ay.x * l.y + az.x * l.z, ax.y * l.x + ay.y * l.y + az.y * l.z, ax.z * l.x + ay.z * l.y + az.z * l.z});
        o.lights[i].colour = {light[3 + i][0] * n / one(0), light[3 + i][1] * n / one(1), light[3 + i][2] * n / one(2)};
        o.lights[i].wrap = std::fabs(light[6][i]);
    }
    std::memcpy(&o.tint, &light[6][3], 4);  // (four bytes there)
    return o;
}

MobyDrawer::MobyDrawer(gpu::Device& device, gpu::ShaderId world, gpu::ShaderId object, int slots) : device_(device), renderer_(device, world, object, slots), staging_(static_cast<std::size_t>(slots)) {}
MobyDrawer::~MobyDrawer() {
    device_.wait_idle();
    for (gpu::Image* i : images_) device_.destroy(i);
    for (auto& s : staging_)
        for (gpu::Buffer* b : s) device_.destroy(b);
}

bool MobyDrawer::begin_frame(int slot, const std::shared_ptr<const MobyModels>& models, std::span<const scene::Object> objects, std::span<const scene::Placement> joints, std::string& error) {
    std::vector<gpu::Buffer*>& staging = staging_[static_cast<std::size_t>(slot)];
    for (gpu::Buffer* b : staging) device_.destroy(b);
    staging.clear();
    error.clear();
    if (models == nullptr || models == refused_) return false;
    if (models != models_) {
        std::vector<gpu::Image*> images;
        std::vector<scene::Texture> textures;
        const Textures all = models->textures != nullptr ? models->textures->all() : Textures{};
        const bool sent = upload_textures(device_, models->mesh, all, images, staging, textures);
        if (!sent || !renderer_.load({models->mesh.objects, models->mesh.indices, models->mesh.ranges, models->models, textures}, error)) {
            device_.wait_idle();
            for (gpu::Image* i : images) device_.destroy(i);
            if (error.empty()) error = "no memory for the mobys";
            if (sent) models_ = nullptr;
            refused_ = models;
            return false;
        }
        for (gpu::Image* i : images_) device_.destroy(i);  // (the renderer waited for the GPU)
        images_ = std::move(images);
        models_ = models;
    }
    return renderer_.begin_frame(slot, objects, joints);
}

}  // namespace rac::level

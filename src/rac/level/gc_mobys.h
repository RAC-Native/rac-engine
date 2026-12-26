// rac/level/gc_mobys.h: the mobys of RAC2, RAC3 and Deadlocked for the native object renderer (rac/scene/object_renderer.h): their
// classes' models, made once, and a frame's mobys as objects, from the game's own records. Which mobys are drawn, in which detail, their
// pose and their light stay the game's: the skinning and the moby program are what is not run.
#pragma once

#include <rac/formats/moby_class.h>
#include <rac/level/gc_level.h>
#include <rac/scene/object_renderer.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rac::level {

// A level's models: every class's details, and each packet of what a class has past them alone (a moby's +0x7c says which it shows).
// Made once and never changed: any thread may read it
struct MobyModels {
    struct Class {
        std::int32_t high = -1, low = -1;  // in `models`; -1: the class has none
        std::vector<std::int32_t> pieces;  // by packet
        std::uint32_t joints = 0;
        bool plain = false;  // some of it has no texture of the level's: what a mirror shows, or a picture the game makes
    };
    std::map<std::uint32_t, Class> classes;  // by what the game calls them (the class's number, an armor's as it likes)
    std::vector<scene::Mesh> models;
    MeshBuilder mesh;
    std::shared_ptr<const OwnTextures> textures;
    const Class* find(std::uint32_t name) const {
        const auto at = classes.find(name);
        return at != classes.end() ? &at->second : nullptr;
    }
};
struct MobySource {
    std::uint32_t name = 0;
    formats::MobyClass shape;
    Remap textures{};  // in OwnTextures::of[kMobys] (an armor's own come after the level's there)
};
// From the level's classes; those of other files (armors, gadgets) added by the game to `sources`. False only when none is read
bool moby_sources(const formats::LevelCore& core, std::vector<MobySource>& out, std::vector<std::string>& left_out);
// From the asset a game's setup made of a class: its packets apart, their bytes as the class has them
struct MobyPackets {
    struct Packet {
        std::uint8_t lod = 0;  // 0 high, 1 low; the others are not read
        std::span<const std::uint8_t> vif, vertices;
    };
    std::uint8_t high = 0, low = 0;  // how many the class has
    std::vector<Packet> packets;
    std::uint32_t joints = 0;
    float scale = 0;
    std::array<float, 4> bounds{};
};
bool moby_source(std::uint32_t name, const MobyPackets& c, const Remap& textures, MobySource& out, std::string& error);
std::shared_ptr<const MobyModels> make_moby_models(std::span<const MobySource> sources, std::shared_ptr<const OwnTextures> textures);

// Where a game keeps what is not at the same place in all: in a moby its scale and its class's number, in a skinning record the eight rows
// of light (its parts follow them, two a row, and one row more). RAC2's and RAC3's; Deadlocked's, whose records also start with the moby's
// place in the list (two bytes at +2)
struct MobyLayout {
    std::uint32_t scale = 0x2c, number = 0xaa, light = 0x40;
};
inline constexpr MobyLayout kDeadlockedMobys{0x70, 0xbc, 0x10};

// The object of the moby whose record is at `at`. `light`: the skinning record's eight rows (MobyLayout::light), which hold its lights in its own
// axes, its colour and its fade. The joints are the game's pose, as its skinning has them (a matrix of 4 rows a joint, the bind's inverse
// in it), added to `joints`; none: as the class was made
scene::Object moby_object(std::span<const std::uint8_t> memory, std::uint32_t at, std::int32_t model, const float light[8][4], std::span<const float> pose,
                          std::vector<scene::Placement>& joints, const MobyLayout& layout = {});

// The models on a device, and a frame's objects drawn after the world. One thread's, the device's
class MobyDrawer {
public:
    // `world`, `object`: rac/scene/shaders.h's; `slots`: the device's
    MobyDrawer(gpu::Device& device, gpu::ShaderId world, gpu::ShaderId object, int slots);
    ~MobyDrawer();
    MobyDrawer(const MobyDrawer&) = delete;
    MobyDrawer& operator=(const MobyDrawer&) = delete;
    // As LevelDrawer::begin_frame. `objects`, `joints`: kept by the caller until the frame's last draw
    bool begin_frame(int slot, const std::shared_ptr<const MobyModels>& models, std::span<const scene::Object> objects, std::span<const scene::Placement> joints, std::string& error);
    bool draw(const scene::View& view, const scene::ObjectList& list) { return renderer_.draw(view, list); }  // (cull_objects' of them)
    scene::ObjectRenderer& renderer() { return renderer_; }

private:
    gpu::Device& device_;
    scene::ObjectRenderer renderer_;
    std::shared_ptr<const MobyModels> models_, refused_;
    std::vector<gpu::Image*> images_;
    std::vector<std::vector<gpu::Buffer*>> staging_;
};

}  // namespace rac::level

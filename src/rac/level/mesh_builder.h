// rac/level/mesh_builder.h: a level's classes and ground (rac/formats) as the world renderer's meshes (rac/scene/world_renderer.h): its
// textures of one size as the layers of one array, triangles by array, clamping and opacity. Plain data in, plain data out.
//
// Once for a level: note() what each thing uses, arrange() the textures, then the things in any order.
#pragma once

#include <rac/formats/level_core.h>
#include <rac/formats/moby_class.h>
#include <rac/formats/shrub_class.h>
#include <rac/formats/terrain.h>
#include <rac/formats/tie_class.h>
#include <rac/scene/object_renderer.h>
#include <rac/scene/world_renderer.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace rac::packs { struct Image; }

namespace rac::level {

// Which of the level's textures a class's local ones are (ClassRecord::textures); 0xff: none
using Remap = std::array<std::uint8_t, 16>;
enum Kind : std::uint32_t { kTerrain, kTies, kShrubs, kFar, kMobys, kKinds };  // (kFar: the pictures of far shrubs)
// The level's textures by kind, their palettes in CSM1's order (as formats::Texture has them)
using Textures = std::array<std::span<const formats::Texture>, kKinds>;

class MeshBuilder {
public:
    struct Layer {
        std::uint32_t kind = 0, index = 0;  // (kind kKinds: no texture, all of it 1)
    };
    struct Array {
        std::uint32_t w = 0, h = 0;
        std::vector<Layer> layers;
    };
    struct Use {  // scene::Range::texture
        std::uint32_t array = 0;
        std::uint8_t clamp = 0;  // bit 0: across, bit 1: down
    };
    std::vector<Array> arrays;
    std::vector<Use> textures;
    std::vector<scene::Vertex> vertices;
    std::vector<scene::TerrainVertex> terrain;
    std::vector<scene::ObjectVertex> objects;
    std::vector<std::uint32_t> indices;
    std::vector<scene::Range> ranges;
    std::vector<scene::ShineVertex> shine_vertices;  // what the ties mirror
    std::vector<std::uint32_t> shine_indices;
    std::vector<scene::ShineRange> shine_ranges;

    void note(const formats::TieClass& c, const Remap& remap);
    void note(const formats::ShrubClass& c, const Remap& remap);
    void note(const formats::TerrainChunk& c);
    void note(const formats::MobyClass& c, const Remap& remap);
    void arrange(const Textures& all, int level = -1);
    // What cannot be drawn (a texture that is not there) is left out, and counted
    scene::Mesh tie(const formats::TieClass& c, const Remap& remap);        // its vertices' colours: the class's mixes
    scene::Mesh shine(const formats::TieClass& c, const Remap& remap);      // what it mirrors (in shine_ranges; empty: nothing)
    float facing_scale = 0.3f, facing_offset = 0.5f;                        // (scene::ShineRange; RAC2's are its own)
    scene::Mesh shrub(const formats::ShrubClass& c, const Remap& remap);    // its 24
    scene::Mesh chunk(const formats::TerrainChunk& c);                      // its own
    // A far shrub's picture (scene::Part::Far): `corner`: four places (x away from the eye, y across, z up), then their texture
    // coordinates; `up`: what its height is moved by, in heights
    scene::Mesh::Span picture(std::uint32_t index, const std::array<std::array<float, 4>, 8>& corner, float up,
                              const std::array<scene::Vec3, 4>& local = {});
    // A moby's detail, in its class's 1024ths, its joints the object's first on; `packet`: that one alone. What has no texture of the
    // level's (nothing named yet, or what a mirror takes) is drawn without one, and counted in `plain`
    static constexpr std::uint32_t kAllPackets = ~0u;
    scene::Mesh::Span moby(const formats::MobyDetail& d, const Remap& remap, std::uint32_t packet = kAllPackets);
    std::size_t left_out = 0, plain = 0;  // triangles
    bool moves = false;                     // the table of colours starts with the level's matrices (scene::moved_layer), kMatrices of them
    static constexpr std::uint32_t kMatrices = 16;
    std::size_t moving = 0, still = 0;      // packets with a picture that moves; those that do not for want of a matrix

    // Array `a`'s texels, its layers' mips one after another: R G B A, 255 = 1
    static std::uint32_t mips_of(std::uint32_t w, std::uint32_t h);
    void texels(std::size_t a, const Textures& all, std::vector<std::uint32_t>& out) const;

private:
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::shared_ptr<const packs::Image>> replacements_;
    struct Place {
        std::int32_t array = -1;
        std::uint32_t layer = 0;
        bool opaque = true;
        float adds = 0;  // (scene::Range's; 0: it does not)
    };
    std::array<std::vector<Place>, kKinds> place_;
    std::array<std::map<std::uint32_t, std::uint32_t>, kKinds> levels_;  // how many of a texture's mips are its own
    std::map<std::pair<std::uint32_t, std::uint8_t>, std::uint16_t> use_of_;
    std::map<std::tuple<std::int32_t, std::uint8_t, bool, float>, std::vector<std::uint32_t>> part_;
    void note(Kind kind, std::uint32_t index, formats::TextureUse use);
    Place none_;
    std::map<std::uint32_t, std::int32_t> pictures_;  // what is mirrored, of the ties': an array of its own
    std::uint16_t use(std::uint32_t array, std::uint8_t clamp);
    Place place(Kind kind, std::uint32_t index) const;
    scene::Mesh::Span end_part();
    template <class Strip, class V>
    void strip(const Strip& s, const Place& at, std::uint8_t clamp, V vertex);
};

}  // namespace rac::level

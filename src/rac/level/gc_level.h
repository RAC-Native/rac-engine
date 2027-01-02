// rac/level/gc_level.h: a level as the native renderers want it (rac/facade/scene.h), read from the tables RAC2, RAC3 and Deadlocked keep
// in memory (Ratchet & Clank 1's records are others). The game gives its memory as bytes from address 0 and where its variables are; it
// gives the textures and which of them each class uses, from the level's files. The geometry is read from the memory itself.
//
//   at a level's start   GcLevel::load: the geometry (a LevelModel, never changed after) and the table of colours
//   every frame          refresh: what the game changes of the records; colours.update and, as the game lights them, colours.light;
//                        read_view; then cull_world(level.world(), view, list) and the frame goes to the drawing (world_frames.h)
#pragma once

#include <rac/formats/world_asset.h>
#include <rac/level/colour_table.h>
#include <rac/level/mesh_builder.h>
#include <rac/scene/world_cull.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace rac::level {

// The addresses of the game's variables, in the level that is loaded (0: the level has no such things)
struct GcTables {
    // ties
    std::uint32_t tie_count = 0;      // how many classes
    std::uint32_t tie_classes = 0;    // the list itself: a class's address each
    std::uint32_t tie_places = 0;     // -> the placements, 0x40 bytes each
    std::uint32_t tie_most = 0;       // the farthest any is drawn, in 16ths
    std::uint32_t tie_instances = 0;  // -> the instances, 0x20 bytes each, when a class's +0x20 is the number of its first (RAC3); 0: it is its
                                      // address (RAC2)
    std::uint32_t tie_colours = 0;    // -> what the lighting leaves for the packets of the ties it lit (read_lit)
    std::uint32_t tie_mirror = 0;     // two floats: what RAC2's ties mirror is looked up by (0: RAC3's and Deadlocked's, which need none)
    std::uint32_t tie_matrices = 0;   // -> 16 of 0x40 bytes: what moves the ties' pictures (0: they stay still, a second one is not drawn)
    // shrubs
    std::uint32_t shrub_count = 0, shrub_classes = 0;  // as the ties'
    std::uint32_t shrub_places = 0;   // -> 0x40 bytes each
    std::uint32_t shrub_colours = 0;  // -> 0x60 bytes each
    std::uint32_t shrub_most = 0;     // a float
    std::uint32_t shrub_corners = 0;  // a far one's picture: 4 places, 4 texture coordinates, 16 bytes each
    float shrub_cutout = 0;           // the opacity from which a shrub's pixel covers: its pass's AREF / 0x80 (RAC2's 0.25; 0: the renderer's)
    float tie_cutout = 0;             // the opacity from which a tie's pixel covers: its pass's AREF / 0x80 (RAC2's 1.0; 0: the renderer's)
    // the ground
    std::uint32_t terrain = 0;        // -> the chunks, 0x40 bytes each
    std::uint32_t terrain_count = 0;
    std::uint32_t terrain_lods = 0;   // three distances in 1024ths, the farthest first
    std::uint32_t terrain_most = 0;   // a float, in 1024ths
    // the view
    std::uint32_t zones = 0;          // 128 bytes
    std::uint32_t camera = 0;         // +0x00 the world's axes in the view, +0x140 the eye
    std::uint32_t projection = 0;     // +0xa0 the near plane in 1024ths, +0xb0 the tangents
    std::uint32_t fog_colour = 0, fog_step = 1;  // R, G, B, so many bytes apart
    std::uint32_t fog_range = 0;      // two distances in 1024ths
    std::uint32_t fog_clear = 0;      // what is left of a thing's colour at each, of 255
    bool local_shrub_quads = false;  // zero size selects the four local corners at the far record's +0x40
};

struct OwnTextures {
    std::array<std::vector<formats::Texture>, kKinds> of;  // (kFar: far_pictures'; kMobys: gc_mobys.h)
    int level = -1; // optional diagnostic for texture pack statistics
    Textures all() const { return {of[0], of[1], of[2], of[3], of[4]}; }
};
// What the level's files say and the memory does not: the textures and, as the load writes their places in the GS's memory over them, which
// ones the classes and the chunks use. What has no name here is not drawn
struct GcSource {
    std::shared_ptr<OwnTextures> textures;
    std::vector<Remap> ties, shrubs;  // by class, in the memory's order (the files')
    std::vector<std::vector<std::vector<std::uint8_t>>> shrub_names;  // by class, packet and texture: the class's local one (ShrubPacket::names)
    std::vector<std::vector<std::uint32_t>> chunk_names;              // by chunk and texture: the level's
    std::vector<std::int32_t> pictures;      // by shrub class: in kFar; -1: none
};
// The names from the level's core on the disc, or from the world asset of RAC3 and Deadlocked (world.mrpw)
bool names_of(const formats::LevelCore& core, GcSource& out, std::string& error);
void names_of(const mrpw::World& world, GcSource& out);
// The pictures of the far shrubs: their classes name them in the GS's memory (4 MB), which has them from the level's load. Into `source`
void far_pictures(std::span<const std::uint8_t> memory, std::span<const std::uint8_t> gs_memory, const GcTables& t, GcSource& source);

// A level's geometry, made once and never changed: any thread may read it
struct LevelModel {
    std::vector<scene::WorldClass> classes;
    std::vector<scene::WorldInstance> instances;
    std::vector<scene::Placement> placements;
    std::vector<scene::Box> boxes;
    std::vector<scene::StandIn> stand_ins;
    std::vector<scene::Mesh> meshes;
    std::vector<scene::Mesh> shines;  // what the ties mirror, by mesh (WorldMeshes::shines)
    MeshBuilder mesh;
    std::vector<std::uint32_t> colours;  // the table as it was when the level was made
    std::shared_ptr<const OwnTextures> textures;
    scene::WorldLevel world() const { return {classes, instances, placements, boxes, 0}; }
};

class GcLevel {
public:
    // False, with why: the level is the game's to draw. Classes that cannot be read are left out, and counted in `left_out`
    bool load(std::span<const std::uint8_t> memory, const GcTables& t, GcSource source, std::string& error);
    // Another level than the loaded one's (or the same one loaded again)
    bool is_other(std::span<const std::uint8_t> memory, const GcTables& t) const { return model == nullptr || key_of(memory, t) != key_; }
    // The distances, what is hidden, the zones and where the ties are (the games turn and move some buildings), as they are now
    void refresh(std::span<const std::uint8_t> memory, const GcTables& t);

    // The ties' colours from where the game's lighting leaves them for its packets: an instance's, of its detail +0x1f, at +0x14 x 16 of
    // *tie_colours (0xffff: it has none). After the lighting, once a frame; how many have them. (A game that takes them earlier, from the
    // class's own colours as they are lit, calls colours.light instead)
    std::uint32_t read_lit(std::span<const std::uint8_t> memory, const GcTables& t);
    // What was never lit has no colours yet: left out of a list (the engine's view may take a tie the game's does not). How many
    std::size_t leave_unlit(scene::DrawList& list) const;

    scene::WorldLevel world() const { return {classes, instances, placements, model->boxes, 0}; }
    // For the drawing (WorldFrames::put takes them): the ties and shrubs moved since the last call; all that ever were since the load, where they are
    std::vector<scene::Moved> take_moved();
    std::vector<scene::Moved> all_moved() const;
    std::int32_t tie_at(std::uint32_t record) const;  // an instance's record's address -> its number, in `colours` and in `instances`
    std::uint32_t tie_class_of(std::uint32_t tie) const { return tie_class_of_[tie]; }
    const formats::TieClass& tie_class(std::uint32_t c) const { return ties_[c]; }

    std::shared_ptr<const LevelModel> model;
    std::vector<scene::WorldClass> classes;      // the ties', the shrubs', the ground
    std::vector<scene::WorldInstance> instances;  // the ties first
    std::vector<scene::Placement> placements;     // by instance
    std::vector<std::uint8_t> zones;
    ColourTable colours;  // (the ties in it: by their numbers)
    std::vector<std::string> left_out;

private:
    std::vector<formats::TieClass> ties_;  // (the table of colours keeps their addresses: fixed from load on)
    std::vector<std::uint32_t> tie_class_of_;
    struct Records {  // a run of ties' records, one after another
        std::uint32_t at, count, first;
    };
    std::vector<Records> records_;  // by address
    std::vector<std::uint32_t> moved_, ever_moved_;  // instances: since take_moved, since the load
    std::vector<std::uint8_t> has_moved_;            // by instance: 1 in moved_, 2 in ever_moved_
    std::uint64_t key_ = 0;
    static std::uint64_t key_of(std::span<const std::uint8_t> memory, const GcTables& t);
};

// The view the game's blocks describe, its zones `level`'s (valid until its next refresh). The distances (draw_distance, lod_distance) and
// near_z's share of another renderer's depths are the game's to add
scene::View read_view(std::span<const std::uint8_t> memory, const GcTables& t, const GcLevel& level);

}  // namespace rac::level

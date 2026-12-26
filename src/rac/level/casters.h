// rac/level/casters.h: a level and its mobys in the sun's maps, whether the view sees them or not (docs/native-level.md, "The sun's maps"):
// a game draws, poses and sends only what its view takes, so shadows made from its draws come and go with the camera. Here what casts is the
// level's own geometry and the classes' models, on the game's thread made and gathered, on the drawing's drawn into maps the game owns.
#pragma once

#include <rac/level/gc_level.h>
#include <rac/level/gc_mobys.h>
#include <rac/level/level_drawer.h>
#include <rac/level/world_frames.h>
#include <rac/look/cascades.h>
#include <rac/scene/keep_casters.h>
#include <rac/scene/kept_map.h>
#include <rac/scene/shaders.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rac::level {

// ---- the models, made once a level ----

// Out of a model made for the maps alone, of what is cut out by its texture's alpha: what lets the light through or gives its own, and marks
// lying flat. The solid, and what an alpha test cuts (leaves, grates), stay:
// - what draws with a texture under a quarter solid of what can be seen of it: a window's glass, a beam of light;
// - what glows: every vertex of a triangle has a colour the light does not change, as `glows` says of a class and a colour of its instances';
// - a shrub with no thickness whose places all lie level: a mark over the floor.
// How many triangles
using Glows = std::function<bool(std::uint32_t cls, std::uint32_t colour)>;
std::size_t leave_out_light(LevelModel& m, const Glows& glows);
// Then, for a map's draws, which ask nothing of what is solid but its place: the solid ranges of each part of a mesh made one, whatever
// their textures, and the textures nothing cut out reads left out of the arrays. How many ranges and layers there were and are
struct Merged {
    std::size_t before = 0, after = 0, layers_before = 0, layers_after = 0;
};
Merged merge_solid(LevelModel& m);
// `level`'s model made into the maps' (it no longer draws a view's): both of these, every colour's alpha whole and a little more, so that
// filtering does not eat the edges of what is cut out (the game lights only what it sees: the others' colours would leave no leaves), nothing
// that mirrors. What a tie's class gives the one colour of its own, in place of its instances' lit ones, glows: lamps, holograms, signs
struct ForMaps {
    std::size_t light = 0;  // triangles left out
    Merged merged;
};
ForMaps make_casting(GcLevel& level);

// The classes' models for the maps alone: what is solid is one draw a mesh and its textures stay out; a part with a texture that no texel of
// passes the mobys' alpha test hides nothing. `alpha_test`: the least alpha that writes a depth, of 0x80. Null: no classes
std::shared_ptr<const MobyModels> casting_mobys(std::vector<MobySource> classes, std::vector<formats::Texture> textures, std::uint32_t alpha_test = 0x60);

// ---- a frame's casters, from the game's thread to the drawing's ----

struct CastFrame {
    std::uint32_t id = 0;                         // the game's, by which the drawing asks for it
    std::vector<scene::WorldClass> classes;       // as the game has them that frame: their distances, what is hidden
    std::vector<scene::WorldInstance> instances;
    scene::Wind wind;
    // The mobys that do not cast from the game's own draws (gc_casters.h), and their poses
    std::shared_ptr<const MobyModels> moby_models;
    std::vector<scene::Object> mobys;
    std::vector<scene::Placement> joints;
};
class CastFrames {
public:
    // The game's: a frame, its view (`world`: id, model and view set) and what moved of `level`
    void put(CastFrame f, WorldFrame world, GcLevel& level);
    void put(CastFrame f, WorldFrame world, ColourTable& colours);  // (a level whose ties never move, as WorldFrames')
    void clear() { worlds_.clear(); }  // another level
    // Whether a LevelCaster draws from here (until then the game need not read its level), and whether it has the model on the GPU (until
    // then the game's own draws of the world cast)
    bool wanted() const { return wanted_.load(std::memory_order_relaxed); }
    bool ready(const LevelModel* m) const { return m != nullptr && ready_.load(std::memory_order_acquire) == m; }
    // The drawing's: false, it is not there (any more). `out` comes back with what it had, to be filled again
    bool take(std::uint32_t id, std::optional<WorldFrames::Taken>& world, CastFrame& out);

private:
    friend class LevelCaster;
    void keep(CastFrame&& f);
    WorldFrames worlds_;
    std::mutex mutex_;
    std::array<CastFrame, WorldFrames::kMost * 2> by_;  // (as many as can wait)
    std::atomic<bool> wanted_{false};
    std::atomic<const LevelModel*> ready_{nullptr};
};

// ---- the drawing's thread ----
class LevelCaster {
public:
    // `device`: initialized, with rac/scene/shaders.h's from `first` on, and living longer than this; `slots`: its own
    LevelCaster(gpu::Device& device, gpu::ShaderId first, int slots, CastFrames& frames);
    ~LevelCaster();
    LevelCaster(const LevelCaster&) = delete;
    LevelCaster& operator=(const LevelCaster&) = delete;
    // Outside a rendering, in the caller's command buffer `cmd` (Device::begin_external); `fresh`: the slot's first time since it was begun.
    // False: nothing of frame `id`'s to draw. `why`: set when something could not be loaded
    bool begin(const void* cmd, int slot, bool fresh, std::uint32_t id, std::string& why);
    // What never moves of the level (all but what the wind sways and what the game ever moved), kept in a map of this class's own between
    // frames. After begin, outside a rendering, for each cascade k that is to be drawn: its map drawn when the kept one no longer serves
    // (scene/kept_map.h: the box has left it; the eye went far enough for other details; something was hidden or shown). `draw` of the same k
    // and c then starts from it. Not called: everything drawn every time. A kept map is 1.25 times as wide as the cascade's, 4 bytes a texel
    void keep(const void* cmd, int slot, int k, const look::Cascade& c);
    // Inside a depth-only rendering of format `depth` the caller began, its viewport (from 0, 0, a cascade's texels wide) and scissor set:
    // what falls in the cascade
    void draw(const void* cmd, int slot, std::uint32_t depth, const look::Cascade& c, int k = -1);
    // Since the last call: what it drew, in how many maps
    struct Stats {
        std::uint32_t maps = 0;
        std::uint64_t things = 0, mobys = 0, draws = 0, triangles = 0;  // (the kept maps' too)
        std::uint32_t kept = 0, kept_drawn = 0;  // maps begun from a kept one; kept ones drawn
    };
    Stats take_stats() { return std::exchange(stats_, {}); }

private:
    struct Kept {
        gpu::Image* image = nullptr;
        scene::KeptMap map;
        std::optional<scene::MapWindow> now;  // where this frame's cascade is in it
        scene::Vec3 eye;
        std::uint64_t of = 0;                 // still_, when it was drawn
        std::uint32_t uses = 0, pause = 0, wait = 0;
    };
    struct Dropped {
        gpu::Image* image;
        int starts;  // slot starts left before no frame reads it
    };
    bool stays(const scene::Item& i, const scene::WorldClass& c) const { return (c.sway == 0 || !windy_) && (i.instance >= moves_.size() || !moves_[i.instance]); }
    bool draw_kept(const void* cmd, int slot, Kept& kept, const scene::CastView& map, int texels);
    void forget_kept();
    template <class Renderer, class List>
    void cast(Renderer& renderer, const List& list, const scene::CastView& map);

    gpu::Device& device_;
    CastFrames& frames_;
    LevelDrawer drawer_;
    MobyDrawer moby_drawer_;
    gpu::ShaderId cast_, cover_;
    std::optional<WorldFrames::Taken> now_;
    CastFrame frame_;
    std::shared_ptr<const LevelModel> loaded_;
    std::shared_ptr<const LevelModel> moves_of_;  // whose `moves_` are
    std::vector<scene::Moved> owed_;  // (moved in a frame drawn in a slot that already had one: the next slot's)
    std::vector<scene::Object> mobys_;  // what the slot's buffers hold
    std::vector<scene::Placement> joints_;
    std::array<Kept, look::kCascades> kept_;
    std::vector<Dropped> dropped_;
    std::vector<bool> moves_;  // by instance: the game has moved it, so it may again
    std::size_t movers_ = 0;
    std::uint64_t still_ = 0;  // what of the level is there and stays where it is, as a number (0: not worked out in this frame)
    bool windy_ = false;
    int slots_;
    scene::DrawList list_;
    scene::ObjectList moby_list_;
    Stats stats_;
};

}  // namespace rac::level

// rac/level/gc_pools.h: the pools of RAC3's levels for the native surface renderer (rac/scene/surface_renderer.h): flat strips of lava, sludge or
// glowing water, a colour under pictures that move over it. The game's code draws each up to five times a frame, once a picture; here
// it is one draw, or one a picture where the pictures are different ones. Only RAC3's has been read.
#pragma once

#include <rac/level/gc_particles.h>
#include <rac/scene/surface_renderer.h>

#include <cstdint>
#include <span>
#include <vector>

namespace rac::level {

struct PoolTables {
    std::uint32_t shapes = 0;  // -> by number, a pool's outline: how many points, 0x10 bytes on the points (a place, not a pointer)
    std::uint32_t sizes = 0;   // 2 x 4 floats: how large each picture is; the second four where three or more are one texture (a place)
    std::uint32_t scale = 0;   // a float: the units a picture's size is in
    std::uint32_t clock = 0;   // the frames so far, 60 a second
    // a pool has the level's fog only while the hero's state is one (a place, its value), or a byte is not 0: else almost none
    std::uint32_t hero_state = 0, fog_state = 0, fog = 0;
    // where the game keeps what it draws between the ties and the shrubs, as SeaTables
    std::uint32_t draw_count = 0, draws = 0, draw_mobys = 0, function = 0;
    // the same of what it draws after the shrubs: a pool one can see through is there
    std::uint32_t later_count = 0, later = 0, later_mobys = 0;
};

// The pools that the game's two lists have, in their order, added to what is there as `view` sees them
void find_pools(std::span<const std::uint8_t> memory, const PoolTables& t, const ParticleTextures& textures, const scene::View& view,
                std::vector<scene::SurfaceVertex>& vertices, std::vector<scene::SurfaceBatch>& batches);
// The one that a moby (its address) is: for a hook on the game's function, which is then not called. False: none of it can be seen. One that
// goes up and down (moby's data + 0x90 not 0) is moved on by that function: see docs/native-level.md
bool read_pool(std::span<const std::uint8_t> memory, const PoolTables& t, const ParticleTextures& textures, const scene::View& view, std::uint32_t moby,
               std::vector<scene::SurfaceVertex>& vertices, std::vector<scene::SurfaceBatch>& batches);

}  // namespace rac::level

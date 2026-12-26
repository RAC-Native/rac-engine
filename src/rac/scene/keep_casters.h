// rac/scene/keep_casters.h: which of cull_casters' things are worth drawing into a map of the sun's, and what of a view's own draws can
// cast in their place. No device, no game.
#pragma once

#include <rac/facade/scene.h>
#include <rac/scene/object_renderer.h>
#include <rac/scene/world_cull.h>

#include <cstdint>
#include <span>
#include <vector>

namespace rac::scene {

// What a map can tell, besides its box
struct MapReach {
    int texels = 2048;     // a side of it
    float most = 220.0f;   // how far from the eye the last of the maps' shadows fall, units
    float slack = 0.1f;    // how far out of the view a shadow still counts, of the box's side: a map may serve more than one frame
};
// Out of cull_casters' list for that map, what cannot be told in the picture: a thing whose shadow falls all outside the view, one under
// four of the map's texels, and one wider than all the shadows reach (a sky built round the level, which would hide the sun from all of it).
// The rest keep their order
void keep_casters(DrawList& list, std::span<const WorldInstance> instances, const View& v, const CastView& map, const MapReach& reach);
void keep_casters(ObjectList& list, std::span<const Object> objects, const View& v, const CastView& map, const MapReach& reach);

// A list with only the items that `keep` (the item, its group) takes, in their order
template <class List, class Keep>
void keep_items(List& list, Keep keep) {
    std::uint32_t kept = 0;
    for (auto& g : list.groups) {
        const std::uint32_t first = kept;
        for (std::uint32_t i = g.first; i < g.first + g.count; ++i)
            if (keep(list.items[i], g)) list.items[kept++] = list.items[i];
        g.first = first, g.count = kept - first;
    }
    list.items.resize(kept);
    std::erase_if(list.groups, [](const auto& g) { return g.count == 0; });
}

// A sphere all inside the view, with a tenth more. A game whose own draws of a frame cast leaves to them only such things: what its clipping
// cuts off casts nothing
bool wholly_seen(const View& v, const Sphere& s);

}  // namespace rac::scene

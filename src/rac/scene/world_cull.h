// rac/scene/world_cull.h: which of a level's world instances a view draws, and how (docs/native-engine.md, N2). One pass over the
// instances with the view's real frustum and distances: what the PS2 games decided for 4:3 and the ports then decided again for
// a wide picture. A pure function of its inputs (any thread, any number of views at once); the renderer turns each Group into one
// instanced draw (the terrain's: one draw a chunk, all with one indirect call).
#pragma once

#include <rac/facade/scene.h>

#include <cstdint>
#include <vector>

namespace rac::scene {

struct Item {
    std::uint32_t instance = 0;  // in WorldLevel::instances
    float morph = 0;             // (Tie) 0 its detail as it is .. 1 the next one's shape; (Terrain) 1: some of its vertices morph
    float alpha = 1;             // (Shrub) its fade
    float nearest = 0;           // nearest depth of the bounds in this view, before the draw sets its near plane
    bool operator==(const Item&) const = default;
};
enum class Part : std::uint8_t {
    Detail0, Detail1, Detail2,
    Far,  // a shrub's stand-in
};
struct Group {
    std::uint32_t cls = 0;
    Part part = Part::Detail0;
    bool faded = false;          // some alpha under 1: drawn after every opaque group
    std::uint32_t first = 0, count = 0;  // in DrawList::items
    bool morphs = false;         // some Item::morph over 0
    std::uint8_t step = 0;       // the shape of its class's it is drawn in: 0 the part's own, n the n'th plainer (WorldClass::steps; Detail0 alone)
    bool operator==(const Group&) const = default;
};
// The opaque groups first, then the faded ones; each in the classes' order, its items in the instances' order
struct DrawList {
    std::vector<Item> items;
    std::vector<Group> groups;
    std::uint32_t tested = 0, visible = 0;  // instances
    // Another order for what covers (WorldRenderer::near_first; empty: the groups' own): a group, or some of a terrain group's chunks
    struct Run {
        std::uint32_t group = 0;             // in `groups`
        std::uint32_t first = 0, count = 0;  // in `covering_chunks`, for the terrain
    };
    std::vector<Run> covering;
    std::vector<std::uint32_t> covering_chunks;  // in `items`
};
// `out` is cleared and filled; its memory is kept from frame to frame
void cull_world(const WorldLevel& level, const View& view, DrawList& out);
// Which of them cast into a map of the sun's: all that reaches the box, seen by `view` or not and whatever its distance, so that a
// shadow does not come and go with what makes it; not what is hidden (WorldClass::hidden, no WorldInstance::zone_groups). A thing the view draws casts in the shape it is drawn in; another, and every chunk of
// the ground, in the one of its distance. The shrubs cast whole: never faded, no stand-ins
void cull_casters(const WorldLevel& level, const View& view, const CastView& map, DrawList& out);

// Two lists compared as sets of drawn things (a port's decision against the game's, a wide view against a narrow one)
struct ListDiff {
    std::uint32_t same = 0, missing = 0, extra = 0;  // missing: in `want` alone; extra: in `got` alone
    std::uint32_t other_detail = 0;                  // the same instance drawn with another part
    float max_morph = 0, max_alpha = 0;              // the largest differences among `same`
};
ListDiff compare(const DrawList& want, const DrawList& got);

}  // namespace rac::scene

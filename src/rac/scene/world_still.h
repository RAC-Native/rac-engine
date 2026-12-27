// rac/scene/world_still.h: a level's ties and shrubs as they stand at one detail, in less: 16 bytes a vertex in place of 40, and those that come
// out the same made one. For a GPU whose time is its vertices': where nothing of a group is on its way to another detail (Group::morphs), the
// draw needs no more of a Vertex than this, and every number in it is the one there was, to the bit: the games keep these meshes in 16 bits.
// The triangles, and their order, are the range's own, without those that two corners at one place make nothing of. (WorldRenderer::set_still; Vertex and Range: world_renderer.h)
#pragma once

#include <rac/scene/world_renderer.h>

#include <cstdint>
#include <vector>

namespace rac::scene {

struct StillVertex {  // (two of 16 bits a word, with their signs, the first the low half)
    std::uint32_t xy = 0;       // where it is, in 1024ths
    std::uint32_t z_layer = 0;
    std::uint32_t uv = 0;       // in 4096ths
    std::uint32_t colour = 0;   // its own, from its instance's first
    bool operator==(const StillVertex&) const = default;
};
static_assert(sizeof(StillVertex) == 16);
struct StillMeshes {
    std::vector<StillVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<IndexRange> ranges;           // by the level's (WorldMeshes::ranges): the terrain's and the stand-ins' have none, nor one with a number that does not fit
    std::vector<std::uint32_t> step_indices;  // their plainer shapes', in the same vertices
    std::vector<IndexRange> steps;            // (WorldMeshes::step_ranges, as many)
};
// False: a number of `v`'s would not be what it was
bool still_vertex(const Vertex& v, StillVertex& out);
void still_meshes(const WorldLevel& level, const WorldMeshes& meshes, StillMeshes& out);

}  // namespace rac::scene

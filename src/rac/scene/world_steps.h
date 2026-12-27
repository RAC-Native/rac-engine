// rac/scene/world_steps.h: plainer shapes of a level's ties and shrubs, for where they are small in the picture. Each has fewer of the shape's own corners, and no point
// of it, nor of its texture, is farther than an error from where it was: a view draws a thing in the plainest one whose error is under so much of a pixel at its depth
// (View::detail_error). With no limit on the distances a level's far side is a million triangles, most of them of things two pixels wide that the PS2 never drew there.
// Worked out once a level from its meshes; a pure function, any thread
#pragma once

#include <rac/scene/world_renderer.h>

#include <atomic>
#include <cstdint>
#include <vector>

namespace rac::scene {

struct WorldSteps {
    std::vector<std::uint32_t> indices;  // as the ranges' own: from their vertex_base
    std::vector<IndexRange> ranges;      // kWorldSteps for each of the level's ranges
    std::vector<std::uint8_t> shapes;    // kWorldSteps for each class: the shape each step is drawn in, 0 the whole one (those that would save little are not used)
};
// Of the instances only each class's first is looked at. False: `stop` was set before the end
bool world_steps(const WorldLevel& level, const WorldMeshes& meshes, WorldSteps& out, const std::atomic<bool>* stop = nullptr);

}  // namespace rac::scene

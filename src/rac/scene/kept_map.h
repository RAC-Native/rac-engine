// rac/scene/kept_map.h: a map of the sun's drawn once for more than one frame: wider than the map a frame wants, with the same texels, so that as
// that one follows the view it stays a window of the kept one, texel for texel. No device, no game.
#pragma once

#include <rac/facade/scene.h>

#include <cstdint>
#include <optional>

namespace rac::scene {

// Where a frame's map is in a kept one: its first texel's, and what turns the kept depths into its own
struct MapWindow {
    std::int32_t x = 0, y = 0;
    float times = 1, plus = 0;
};
struct KeptMap {
    static constexpr int kMore = 8;  // on each side, one part in so many of the frame's map
    CastView box;
    int texels = 0;  // a side

    // Round the map `now`, of `now_texels` a side (a multiple of kMore: else nothing is kept, texels 0)
    static KeptMap round(const CastView& now, int now_texels);
    // Nothing: this one does not hold all of `now`, or not by whole texels (look::CascadeFit's boxes go by whole ones)
    std::optional<MapWindow> window(const CastView& now, int now_texels) const;
};

}  // namespace rac::scene

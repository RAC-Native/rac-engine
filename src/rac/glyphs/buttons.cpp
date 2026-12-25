#include <rac/glyphs/glyphs.h>

#include "rac_glyphs_buttons.h"

#include <array>
#include <iterator>

namespace rac::glyphs {

Icon button(Button b) {
    static const auto icons = [] {
        std::array<Icon, static_cast<size_t>(Button::kCount)> out{};
        const uint32_t* at = kButtons;
        for (size_t i = 0; i < out.size(); ++i) {
            const auto id = static_cast<Button>(i);
            const int w = id == Button::kStart || id == Button::kSelect ? 44 : id >= Button::kL1 && id <= Button::kR2 ? 24 : 16;
            out[i] = {w, 16, at};
            at += w * 16 * kIconScale * kIconScale;
        }
        return out;
    }();
    static_assert(std::size(kButtons) == (11 * 16 + 4 * 24 + 2 * 44) * 16 * kIconScale * kIconScale);
    return b < Button::kCount ? icons[static_cast<size_t>(b)] : Icon{};
}

}  // namespace rac::glyphs

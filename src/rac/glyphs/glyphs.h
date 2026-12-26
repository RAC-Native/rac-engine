#pragma once
// rac/glyphs/glyphs.h — the games' lettering and pad buttons at the output's resolution, from outlines drawn for RAC Native
// (docs/glyphs.md). A game keeps its own text: which letter goes where, its colours, its timing. Here are the picture of a
// letter for the cell the game's font gives it, the PlayStation buttons, and the drawing of a strip packed from SVGs
// (tools/glyphs/pack_svg.py) at any density. Pixels are the GS's: 0xAABBGGRR, alpha 0..128, straight colour. No game header, no GPU.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace rac::glyphs {

inline constexpr int kIconScale = 8;  // a strip's pixels for each pixel of the game

// A drawing of a strip: `width` x `height` game pixels, kIconScale times as many each way
struct Icon {
    int width = 0, height = 0;
    const uint32_t* pixels = nullptr;
    explicit operator bool() const { return pixels != nullptr; }
};

// `icon` into the `width * scale` x `height * scale` pixels at `dest` (rows `stride` apart), by area at any scale (1..): a
// transparent neighbour never darkens an edge.
void draw_icon(const Icon& icon, uint32_t* dest, int stride, int scale);

// The controller's buttons: 16 x 16, the shoulders 24 x 16, Start and Select 44 x 16
enum class Button : uint8_t {
    kDpad, kCross, kCircle, kTriangle, kSquare, kL1, kR1, kL2, kR2, kStickL, kStickR, kL3, kR3, kStart, kSelect, kDpadVertical, kDpadHorizontal,
    kCount
};
Icon button(Button b);

// A TrueType face from bytes in the program (trusted: only our own files)
class Face {
public:
    explicit Face(std::span<const uint8_t> ttf);
    ~Face();
    Face(Face&&) noexcept;
    Face& operator=(Face&&) noexcept;

    bool has(char32_t c) const;
    // `c`'s outline fitted into the `w` x `h` cell at `dest` (rows `stride` apart), its ink's box `inset_x` / `inset_y` pixels
    // from the cell's sides: the game's cell is the letter's own box, so its advances and its baseline stay the game's. White
    // (0x808080, the GS's 1), the coverage in the alpha. False, nothing written: no such letter or no ink.
    bool draw(char32_t c, uint32_t* dest, int stride, int w, int h, float inset_x, float inset_y) const;

    // A line of text of our own, with the face's own advances and kerning (a window of the program's, not the game's): `size` from
    // the highest ascender to the lowest descender, in pixels. Its length, and its drawing over the opaque pixels of `dest`
    // (0xAABBGGRR, alpha 0..255; `w` x `h`, rows `w` apart; what falls outside is cut) from `x` on the baseline `y`.
    float length(std::u32string_view text, float size) const;
    void write(std::u32string_view text, uint32_t* dest, int w, int h, float x, float y, float size, uint32_t colour) const;

private:
    struct Info;
    std::unique_ptr<Info> info_;
};

// Veldin: the wide square letters of the third game (art/veldin.py)
std::span<const uint8_t> veldin();

}  // namespace rac::glyphs

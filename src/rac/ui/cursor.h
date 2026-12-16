#pragma once
// rac/ui/cursor.h — the cursor's picture in a game's colours, drawn here (no file, no game data): a big arrow with a dark
// outline and an edge, as RGBA8 for the window library's own cursor (glfwCreateCursor, SDL_CreateColorCursor). The system
// draws it: no frame of lag behind the hand, and the same on X11, Wayland and Windows whatever the game renders with
// (docs/menu-pointer.md, "The cursor").
#include <cstdint>
#include <vector>

namespace rac::ui {

struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
};
struct CursorStyle {
    Rgb top{255, 255, 255}, bottom{200, 200, 200};  // the face, shaded downwards
    Rgb edge{150, 150, 150};                        // the rim around it
    Rgb outline{10, 10, 14};                        // outside of the rim: seen on any background
};
struct CursorImage {
    int size = 0;          // square
    int hot_x = 0, hot_y = 0;
    std::vector<uint8_t> rgba;  // size * size * 4, straight alpha
};
CursorImage cursor_image(int size, const CursorStyle& style);
// The size for a window `height` tall (in the cursor's units): about a sixteenth, between 32 and 64 (above 64 some drivers
// leave the hardware cursor).
int cursor_size(int height);

}  // namespace rac::ui

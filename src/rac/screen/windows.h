#pragma once
// rac/screen/windows.h - picture-in-picture windows over the game: where they are, and what the mouse and a pad do to them
// (docs/screen-share.md). No drawing and no text: a game draws each window's box, its picture and the marks it asks about.
//
// A window keeps its place as parts of the screen, not pixels: another resolution or shape leaves it in the same corner. New ones
// open in the place the last one with their turn had (layout(), which a game keeps in its settings), or in a free corner.
//
//   windows.screen(448 * aspect, 448);                       // the canvas the game draws them on
//   windows.open(member);   windows.shape(member, 16.0f / 9);
//   mouse:  if (windows.mouse(x, y, down)) ...               // it was theirs: not the menu's behind, nor the game's
//   pad:    windows.move(member, dx, dy);  windows.grow(member, d);
//   draw:   for (const Window& w : windows.all()) ...         // the last one is on top
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rac::screen {

struct Window {
    uint8_t id = 0;
    float x = 0, y = 0, w = 0, h = 0;  // on the canvas now
    float aspect = 16.0f / 9;
    float across = 1, down = 0;  // its place in the room it leaves free, 0 .. 1 each way
    float tall = 0.27f;          // its height, of the canvas's
    int turn = 0;                // the first to open, the second ..: whose remembered place it has
};

class Windows {
public:
    static constexpr float kSmallest = 0.14f, kLargest = 0.75f;  // a window's height, of the canvas's
    static constexpr int kTurns = 4;                             // places remembered

    enum class Part { kNone, kBody, kClose, kCorner };

    void screen(float width, float height, float margin = 8);
    float width() const { return width_; }
    float height() const { return height_; }
    bool open(uint8_t id);  // false: open already (it comes to the front)
    void close(uint8_t id);
    void close_all();
    bool is_open(uint8_t id) const { return find(id) != nullptr; }
    const Window* find(uint8_t id) const;
    const std::vector<Window>& all() const { return windows_; }
    void shape(uint8_t id, float aspect);

    // The mouse at a point of the canvas. A press on a window brings it to the front and drags it, on its corner (the one towards
    // the middle of the screen) makes it larger or smaller, on its cross closes it. true: it is over a window, or holds one
    bool mouse(float x, float y, bool down);
    bool holding() const { return held_ != Part::kNone; }
    Part over(uint8_t id) const;               // what the mouse is over, for the marks
    void corner(const Window& w, float& x, float& y) const;  // the corner that sizes it
    void cross(const Window& w, float& x, float& y) const;   // the middle of its cross
    bool take_closed(uint8_t& id);             // a window its cross closed (once)

    void move(uint8_t id, float dx, float dy);  // canvas units
    void grow(uint8_t id, float dh);            // its height, canvas units; its place stays
    void next_corner(uint8_t id);               // a pad's quick way: from corner to corner

    std::string layout() const;           // the places, as a word for a settings file
    void set_layout(std::string_view s);  // (what is not a layout is left out)

private:
    struct Place {
        float across = 1, down = 0, tall = 0.27f;
        bool known = false;
    };
    Window* at(uint8_t id);
    void lay(Window& w) const;
    void put(Window& w, float x, float y) const;
    void keep(const Window& w);
    Part part(const Window& w, float x, float y) const;

    float width_ = 448 * 16.0f / 9, height_ = 448, margin_ = 8;
    std::vector<Window> windows_;
    Place places_[kTurns];
    std::vector<uint8_t> closed_;
    Part held_ = Part::kNone;
    uint8_t held_id_ = 0;
    bool was_down_ = false;
    float mouse_x_ = -1, mouse_y_ = -1, grip_x_ = 0, grip_y_ = 0;
};

}  // namespace rac::screen

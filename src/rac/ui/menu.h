#pragma once
// rac/ui/menu.h — what the pointer does in a game's menu. The game registers its items' boxes as it draws them (so they
// are always where they are seen, whatever the language, the resolution or a list's scroll) and, once a frame before its
// own menu code, asks what the pointer did. The answer is in the menu's terms (choose this item, confirm it, go back, one
// step along the list, this slider at this level): the game turns it into its own selection and its own pad buttons, so its
// rules, sounds and animations are the ones it always had. docs/menu-pointer.md
#include <rac/ui/pointer.h>

#include <cstdint>
#include <vector>

namespace rac::ui {

struct Item {
    enum class Kind : uint8_t {
        kChoice,  // hovered: chosen; clicked: confirmed
        kButton,  // clicked: its own `action`, nothing chosen (the "Yes" of a question, the "<" of a value)
        kSlider,  // a choice whose level follows the mouse while it is held, over `track`
    };
    Kind kind = Kind::kChoice;
    uint32_t owner = 0;  // the list, page or widget it belongs to: the game's own name for it
    int32_t index = 0;   // its place there
    Rect box;            // on the canvas
    uint32_t action = 0; // what confirming it does, the game's own word (its pad's buttons); 0: the menu's confirm
    Rect track;          // kSlider
};

struct Choice {
    uint32_t owner = 0;
    int32_t index = -1;
    bool operator==(const Choice&) const = default;
};

// What to do this frame. Several may be set (a click on an item not chosen yet: choose, and the confirm when it is).
struct Step {
    bool choose = false;  // `item` is to become the chosen one
    bool confirm = false;
    bool back = false;
    bool drag = false;    // `level` 0..1 for `item`
    int scroll = 0;       // -1 the one before, 1 the one after
    Item item;
    float level = 0.0f;
};

class Menu {
public:
    // A confirm waits for its item to be the chosen one this many frames (a game that moves its focus at the frame's end),
    // then is dropped.
    static constexpr int kConfirmWait = 12;

    void clear();              // at the start of the menu's drawing
    void add(const Item& i);   // in the order drawn: the last one over a point has it
    bool any(uint32_t owner) const;
    const Item* at(float x, float y) const;
    const std::vector<Item>& items() const { return items_; }

    // `chosen`: the menu's own choice now. `free_click`: a click on no item confirms the chosen one (a page with nothing to
    // point at: a picture, a text to be left).
    Step step(const PointerFrame& p, Choice chosen, bool free_click = false);
    void cancel();  // a page change: nothing pending, nothing dragged
    bool over_item() const { return over_; }  // (the cursor's look)

private:
    static bool same(const Item& a, const Item& b) { return a.owner == b.owner && a.index == b.index && a.kind == b.kind && a.action == b.action; }
    std::vector<Item> items_;
    Item pressed_, pending_;
    bool press_ = false, press_free_ = false, drag_ = false, over_ = false;
    int wait_ = 0;
};

}  // namespace rac::ui

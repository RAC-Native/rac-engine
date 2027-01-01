#pragma once
// rac/settings/graphics.h — the display and graphics settings of this machine: the rows, their values, and the preferences file
// (docs/options-menu.md, "Display and Graphics"). The keys and values are RAC1's graphics_options.txt, which RAC3 shares.
//
// The engine holds the rows at least three games have. A game's other rows (its lighting, its menus ...) stay the game's: they
// live in the same file, and are read and written through Preferences::own. A file is one "key value" a line, '#' a comment.
//
// Values only: no window, no renderer, no environment variable. Not locked: a game that sets them on two threads keeps its own.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rac::settings {

// Appended to, never renumbered: the numbers are in the players' files.
enum class Aspect : uint8_t { kOriginal = 0, k16x9 = 1, kWindow = 2, k21x9 = 3 };  // (kOriginal: the game's own 4:3 view)
enum class Hud : uint8_t { kOriginal = 0, k16x9 = 1, k21x9 = 2, k32x9 = 3, kFit = 4 };  // (the box the HUD spreads to)

struct Graphics {
    // the window's
    bool fullscreen = false;
    std::string monitor;  // by its name (a system's order of them is not stable); empty: the primary
    int window_w = 960, window_h = 720;  // the size in a window
    bool vsync = true;
    int fps_cap = 60;  // pictures a second, 0 unlimited
    bool focus_pause = false;  // the game held while the window has not the focus
    // the picture's
    int render_scale = 100;  // the 3D's resolution: percent of the picture's on the window, 0 the PS2's own (kRenderScales)
    Aspect aspect = Aspect::kOriginal;
    bool stretch = false;  // a picture of another shape than the window's: stretched to it, or with black bars
    Hud hud = Hud::kOriginal;
    int fov = 100;  // percent of the original's
    int lod = 0;    // 0 Original, 1 Low, 2 Medium, 3 High, 4 Maximum
    bool texture_original = false;  // the PS2's mip choice, or every level the GPU's
    // the additions'
    bool enhanced = false;  // Graphics: Original (the rows of the additions kept, not applied) or Enhanced
    int ao = 0;             // ambient occlusion, 0 Off, 1 .. kAoModes - 1: kAoNames
    int ao_intensity = 75;  // percent
    bool operator==(const Graphics&) const = default;
};

// The values the rows step through. A number read from a file moves to the nearest one.
struct Size {
    int w, h;
};
inline constexpr Size kSizes[] = {{640, 480},   {854, 480},   {800, 600},   {1024, 576},  {960, 720},   {1024, 768},
                                  {1280, 720},  {1280, 960},  {1366, 768},  {1600, 900},  {1600, 1200}, {1920, 1080},
                                  {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}};  // (the row's; a file's may be any in kSizeMin .. kSizeMax)
inline constexpr Size kSizeMin = {320, 240}, kSizeMax = {16384, 16384};
inline constexpr int kFpsCaps[] = {30, 60, 120, 144, 240, 0};
inline constexpr int kRenderScales[] = {0, 50, 75, 100, 125, 150, 175, 200};  // (one list for every game: "The resolution", below)
inline constexpr int kFovs[] = {75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 130, 140, 150};
inline constexpr int kLodCount = 5;
inline constexpr int kAoIntensities[] = {25, 50, 75, 100, 125};
inline constexpr const char* kAoNames[] = {"Off",      "SSAO",      "SSAO+",    "HBAO", "GTAO",    "GTAO 1/2",
                                           "SSAO 1/2", "SSAO+ 1/2", "HBAO 1/2", "MXAO", "MXAO 1/2"};
inline constexpr int kAoModes = static_cast<int>(sizeof kAoNames / sizeof kAoNames[0]);

enum class Row : uint8_t {
    kDisplay, kMonitor, kWindow, kVsync, kFpsCap, kFocusPause,          // the window's
    kRenderScale, kAspect, kFit, kHud, kFov, kLod, kTextureDetail,      // the picture's
    kGraphics, kAo, kAoIntensity,                                       // the additions'
    kCount
};
const char* key(Row r);  // its name in the file

using Line = std::pair<std::string, std::string>;  // a key and its value

struct Preferences {
    Graphics graphics;
    // The file's other lines, in its order: the game's own rows, and the ones a newer build wrote. Written back as they are.
    std::vector<Line> own;

    std::string own_text(std::string_view key, std::string_view fallback = {}) const;
    int own_number(std::string_view key, int fallback) const;  // (the fallback when it is not a number too)
    void set_own(std::string_view key, std::string_view value);
    void set_own(std::string_view key, int value) { set_own(key, std::string_view(std::to_string(value))); }
};

constexpr uint32_t bit(Row r) { return 1u << static_cast<int>(r); }
constexpr uint32_t bit(Aspect a) { return 1u << static_cast<int>(a); }
inline constexpr uint32_t kAllRows = bit(Row::kCount) - 1;

// What a game has.
struct Game {
    Preferences defaults;
    // Its rows. Another's line in the file is a line of `own`, its value in Graphics the default.
    uint32_t rows = kAllRows;
    uint32_t aspects = bit(Aspect::kOriginal) | bit(Aspect::k16x9) | bit(Aspect::kWindow);
    std::string header;  // the file's first line, a comment, without its '#'
    // An older file's line of this game's, whose key or value is not the one above (a word for a number, a renamed row): put
    // into the preferences here and true returned; false leaves the line to the engine. Asked first, for every line.
    std::function<bool(Preferences&, std::string_view key, std::string_view value)> old_line;
};

// Every value moved into its row's range: the nearest of a list, the game's default for one it has not.
Graphics clamped(Graphics g, const Game& game);

// One row given as the file has it; false: not a row of the game's. A value that makes no sense leaves the row as it was.
bool apply(Graphics& g, const Game& game, std::string_view key, std::string_view value);

// The file's text both ways. A line without its value, or missing, leaves the default. "key=value" is read too.
Preferences from_text(std::string_view text, const Game& game);
std::string to_text(const Preferences& p, const Game& game);

// The file at `path`. load: the defaults when there is none. save: through a temporary file, its folder made when missing;
// false when it could not be written (the old file is then as it was).
Preferences load(const std::filesystem::path& path, const Game& game);
bool save(const std::filesystem::path& path, const Preferences& p, const Game& game);

// The resolution, the same in every game (docs/options-menu.md, "The resolution"): the window's or the screen's (Window Size, Display
// Mode), how the picture fills it (Aspect Ratio, Fit to Screen), then how many pixels the 3D is drawn with (Render Resolution).
inline constexpr int kOriginalLines = 448;  // the PS2's picture

// The size a game's window has the first time, while the player's file has no `window`: 85 % of the monitor's usable height, in the shape
// of the picture the game starts with (4:3, or the monitor's own where that picture fills the screen), and no wider than 95 % of it.
// `usable`: the monitor without the desktop's bars, in the window's units; not known (0): 960 x 720's height.
Size first_window(Size usable, float shape);
// The box a picture of shape `aspect` takes on an output of w x h pixels: with black bars, or all of it.
Size picture_size(Size output, float aspect, bool stretch);
// What the 3D is drawn at, times that box: render_scale's percent, or for 0 the PS2's lines over the box's (never more than 1).
float render_share(int render_scale, int picture_h);
// The pixels it gives.
Size render_size(int render_scale, Size picture);
// The row's value: "x1.50 (2160x1620)", "Original (597x448)"; without the pixels while they are not known (a side 0). `original`: the
// word in the game's language. Its signs are in the games' own fonts, which have no '%'.
std::string render_scale_text(int render_scale, Size drawn, std::string_view original = "Original");

// For a renderer that draws only whole multiples of the PS2's picture (the GS replica without the MRP): how many times, 1 .. most.
// x1.00 takes the next multiple up, unless the one below lacks at most a quarter of the PS2's lines (960 lines 2, 1080 and 1440 lines
// 3); the other scales the multiple nearest to their lines. `budget`, when not 0: the most pixels x1.00 may take; a scale over it then
// climbs evenly from there to what x2.00 asks, so every multiple can still be chosen. A greater scale never draws less.
int original_times(int render_scale, Size picture, int most, double budget = 0);
// The row's next (or previous, dir < 0) value for such a renderer, going round: each step draws another multiple, `times` of a scale.
// Of the scales that draw the same, x1.00 is offered, else the least; `now` when every scale draws the same.
int next_render_scale(int now, int dir, const std::function<int(int)>& times);

}  // namespace rac::settings

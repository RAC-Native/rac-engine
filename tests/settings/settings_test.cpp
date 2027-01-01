// tests/settings/settings_test.cpp: rac::settings (rac/settings/graphics.h). The four games' files as they write them today are
// read here, each with the description a game would give: that all four can move to it without losing a player's settings.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdlib>

#include "check.h"
#include "rac/settings/graphics.h"

using namespace rac::settings;

namespace {

int number(std::string_view v) { return std::atoi(std::string(v).c_str()); }

// graphics_options.txt as RAC1 and RAC3 write it (RAC1's rows of its own are the lines after fps_cap that are not the engine's)
constexpr const char* kRac1File =
    "display 1\nmonitor DELL U2720Q 27\nwindow 1920 1080\nrender_scale 150\naspect 2\nfit 1\nlod 3\nfov 110\nvsync 0\nfps_cap 144\n"
    "lighting 3\ndynamic_shadows 1\nambient_occlusion 9\ntexture_detail 1\nshadow_strength 70\nao_intensity 100\nhud 4\nrenderer auto\n"
    "graphics 1\nlighting_quality 2\ngrass 0\n";

// settings.ini as RAC2 writes it: key=value, the cap and the HUD by their place in its own lists, its modes of occlusion
constexpr const char* kRac2File =
    "hd_fonts=1\nfocus_pause=1\nvibration=low\naspect=1\nfit=0\nhud=3\nfullscreen=1\nvsync=0\nfps_cap=3\nrender_scale=125\nfov=90\n"
    "lod=75\nwindow=1600x900\nmonitor=LG HDR 4K\ntexture_detail=0\ngraphics=1\nambient_occlusion=3\nao_intensity=125\n";

Game rac2() {
    Game g;
    g.old_line = [](Preferences& p, std::string_view key, std::string_view v) {
        constexpr int kCaps[] = {30, 60, 120, 144, 240, 0}, kAo[] = {0, 9, 10, 3};
        const int n = number(v);
        if (key == "fullscreen") p.graphics.fullscreen = n != 0;
        else if (key == "fps_cap") p.graphics.fps_cap = kCaps[n < 0 || n > 5 ? 5 : n];
        else if (key == "hud") p.graphics.hud = n == 3 ? Hud::kFit : static_cast<Hud>(n);
        else if (key == "lod") p.graphics.lod = n / 25;
        else if (key == "ambient_occlusion") p.graphics.ao = kAo[n < 0 || n > 3 ? 0 : n];
        else return false;
        return true;
    };
    return g;
}

// graphics.txt as Deadlocked writes it: words. (Its render scale was in multiples of the PS2's: its own to read, tests of the game)
constexpr const char* kDeadlockedFile =
    "# this machine's settings\ndisplay fullscreen\nwindow 1600 1200\nrender_scale 75\nwidescreen 21:9\nvsync 0\nfocus_pause 1\nmenu_mouse 0\n";

Game deadlocked() {
    Game g;
    g.rows = bit(Row::kDisplay) | bit(Row::kWindow) | bit(Row::kVsync) | bit(Row::kFocusPause) | bit(Row::kRenderScale) | bit(Row::kAspect);
    g.aspects = bit(Aspect::kOriginal) | bit(Aspect::kWindow) | bit(Aspect::k16x9) | bit(Aspect::k21x9);
    g.defaults.graphics.window_w = 1280, g.defaults.graphics.window_h = 960;
    g.defaults.set_own("menu_mouse", 1);
    g.header = "this machine's settings";
    g.old_line = [](Preferences& p, std::string_view key, std::string_view v) {
        if (key == "display" && (v == "window" || v == "fullscreen")) return p.graphics.fullscreen = v == "fullscreen", true;
        if (key != "widescreen") return false;
        p.graphics.aspect = v == "auto" ? Aspect::kWindow : v == "16:9" ? Aspect::k16x9 : v == "21:9" ? Aspect::k21x9 : Aspect::kOriginal;
        return true;
    };
    return g;
}

std::string file_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

}  // namespace

int main() {
    const Game any;
    {  // no file, an empty one, a file of comments: the defaults
        CHECK(from_text("", any).graphics == Graphics{});
        CHECK(from_text("\n# display 1\n\n", any).graphics == Graphics{} && from_text("# x", any).own.empty());
        Game g;
        g.defaults.graphics.fov = 120;
        g.defaults.set_own("mine", 7);
        const Preferences p = from_text("vsync 0\n", g);
        CHECK(p.graphics.fov == 120 && !p.graphics.vsync && p.own_number("mine", 0) == 7);
    }
    {  // every row, changed, there and back; the file's keys and numbers do not move
        Preferences p;
        p.graphics = {true, "A monitor", 1280, 720, false, 0, true, 175, Aspect::kWindow, true, Hud::k32x9, 75, 4, true, true, 10, 25};
        p.set_own("grass", 2);
        const std::string t = to_text(p, any);
        CHECK(t == "display 1\nmonitor A monitor\nwindow 1280 720\nvsync 0\nfps_cap 0\nfocus_pause 1\nrender_scale 175\naspect 2\nfit 1\n"
                   "hud 3\nfov 75\nlod 4\ntexture_detail 1\ngraphics 1\nambient_occlusion 10\nao_intensity 25\ngrass 2\n");
        const Preferences q = from_text(t, any);
        CHECK(q.graphics == p.graphics && q.own == p.own && to_text(q, any) == t);
        CHECK(from_text(to_text({}, any), any).graphics == Graphics{});  // (an empty monitor takes nothing of the next line)
    }
    {  // values out of their range: the nearest, or the line left out
        const Graphics g = from_text("window 10 10\nfps_cap 100\nrender_scale 9999999999999\naspect 7\nhud -1\nfov 1000\nlod 5\nambient_occlusion 11\nao_intensity 60\n", any).graphics;
        CHECK(g.window_w == 960 && g.window_h == 720 && g.fps_cap == 120 && g.render_scale == 100 && g.aspect == Aspect::kOriginal);
        CHECK(g.hud == Hud::kOriginal && g.fov == 150 && g.lod == 0 && g.ao == 0 && g.ao_intensity == 50);
        const Graphics w = from_text("vsync\ndisplay yes\nwindow 1280\nfov x\n", any).graphics;
        CHECK(w == Graphics{});
        CHECK(from_text("window 1920x1080", any).graphics.window_h == 1080 && from_text("fps_cap 2147483647", any).graphics.fps_cap == 240);
        Graphics bad;
        bad.window_w = 0, bad.fov = -5, bad.lod = 9, bad.ao = -1, bad.fps_cap = 61, bad.render_scale = 60, bad.aspect = Aspect::k21x9, bad.hud = static_cast<Hud>(9);
        const Graphics c = clamped(bad, any);
        CHECK(c.window_w == 960 && c.fov == 75 && c.lod == 0 && c.ao == 0 && c.fps_cap == 60 && c.render_scale == 50);
        CHECK(c.aspect == Aspect::kOriginal && c.hud == Hud::kOriginal);
    }
    {  // the render scale: one list, the PS2's own first
        CHECK(from_text("render_scale 0", any).graphics.render_scale == 0 && from_text("", any).graphics.render_scale == 100);
        CHECK(from_text("render_scale 110", any).graphics.render_scale == 100 && from_text("render_scale 900", any).graphics.render_scale == 200);
    }
    {  // the picture's box, the pixels drawn, the row's words
        const auto is = [](Size s, int w, int h) { return s.w == w && s.h == h; };
        CHECK(is(picture_size({1920, 1080}, 4.0f / 3.0f, false), 1440, 1080) && is(picture_size({1920, 1080}, 4.0f / 3.0f, true), 1920, 1080));
        CHECK(is(picture_size({1000, 1000}, 16.0f / 9.0f, false), 1000, 563) && is(picture_size({0, 0}, 1.5f, false), 0, 0));
        CHECK(is(render_size(100, {2560, 1440}), 2560, 1440) && is(render_size(50, {2560, 1440}), 1280, 720) && is(render_size(200, {1440, 1080}), 2880, 2160));
        CHECK(is(render_size(0, {1920, 1440}), 597, 448) && is(render_size(0, {512, 384}), 512, 384) && is(render_size(100, {0, 0}), 0, 0));
        const auto first = [](Size usable, float shape, int w, int h) { const Size s = first_window(usable, shape); return s.w == w && s.h == h; };
        CHECK(first({1920, 1080}, 4.0f / 3.0f, 1224, 918) && first({5120, 1440}, 4.0f / 3.0f, 1632, 1224) && first({5120, 1440}, 32.0f / 9.0f, 4352, 1224));
        CHECK(first({1080, 1920}, 4.0f / 3.0f, 1026, 770) && first({0, 0}, 4.0f / 3.0f, 960, 720) && first({320, 200}, 4.0f / 3.0f, 320, 240));
        CHECK(render_scale_text(125, {1800, 1350}) == "x1.25 (1800x1350)" && render_scale_text(50, {0, 0}) == "x0.50");
        CHECK(render_scale_text(0, {597, 448}, "Originale") == "Originale (597x448)" && render_scale_text(0, {0, 0}) == "Original");
    }
    {  // whole multiples of the PS2's picture
        const Size tv = {1920, 1440}, hd = {1920, 1080}, wide = {5120, 1440};
        CHECK(original_times(100, {1280, 960}, 4) == 2 && original_times(100, {1440, 1080}, 4) == 3 && original_times(100, tv, 4) == 3);
        CHECK(original_times(0, tv, 4) == 1 && original_times(50, tv, 4) == 2 && original_times(200, tv, 4) == 4 && original_times(200, tv, 5) == 5);
        CHECK(original_times(100, {0, 0}, 4) == 1 && original_times(50, {320, 240}, 4) == 1);
        // (a budget: within it nothing changes; over it x1.00 is the most that fits, and every multiple stays in reach)
        CHECK(original_times(100, wide, 4, 1.5e6) == 1 && original_times(100, wide, 4) == 3 && original_times(100, hd, 4, 1e9) == 3);
        CHECK(original_times(125, wide, 4, 1.5e6) == 2 && original_times(150, wide, 4, 1.5e6) == 3 && original_times(200, wide, 4, 1.5e6) == 4);
        for (const Size s : {tv, hd, wide, Size{3440, 1440}, Size{2560, 1080}, Size{7680, 2160}, Size{800, 600}})
            for (const double budget : {0.0, 1.5e6, 3e6})
                for (int last = 0; const int scale : kRenderScales) {
                    const int n = original_times(scale, s, 4, budget);
                    CHECK(n >= last && n >= 1 && n <= 4);
                    last = n;
                }
        // (4K at 200 %: half of x1.00 draws half; each step another picture, both ways round)
        const Size uhd = {2720, 2040};
        CHECK(original_times(50, uhd, 5) == 2 && original_times(75, uhd, 5) == 3 && original_times(100, uhd, 5) == 5);
        const auto steps = [](Size s, int most, double budget, int dir) {
            const auto times = [&](int scale) { return original_times(scale, s, most, budget); };
            std::vector<int> seen;
            for (int v = next_render_scale(100, dir, times); seen.size() < 9; v = next_render_scale(v, dir, times)) {
                seen.push_back(v);
                if (v == 100) break;
            }
            return seen;
        };
        const double four = 4.0 / 3.0 * 1792 * 1792 * 1.01;
        CHECK((steps(uhd, 5, four, 1) == std::vector<int>{125, 0, 50, 75, 100}));
        CHECK((steps(uhd, 5, four, -1) == std::vector<int>{75, 50, 0, 125, 100}));
        CHECK((steps({1280, 960}, 5, four, 1) == std::vector<int>{125, 175, 0, 100}));
        CHECK((steps(wide, 4, 1.5e6, 1) == std::vector<int>{125, 150, 175, 100}));
        CHECK(next_render_scale(150, 1, [](int) { return 1; }) == 150 && next_render_scale(75, 1, [&](int s) { return original_times(s, {1280, 960}, 5); }) == 125);
    }
    {  // a row the game has not, a newer build's row: kept as they are, in their order; the last of two lines counts
        Game g;
        g.rows = bit(Row::kVsync);
        const Preferences p = from_text("later a b  c\r\nvsync 0\r\nfov 75\r\nvsync 1\nlater d\n=\n", g);
        CHECK(p.graphics == Graphics{} && to_text(p, g) == "vsync 1\nlater d\nfov 75\n");
    }
    {  // the game's own rows
        Preferences p;
        p.set_own("name", " two\nlines ");
        p.set_own("n", 3);
        p.set_own("n", 4);
        CHECK(p.own.size() == 2 && p.own_text("name") == "two lines" && p.own_number("n", 0) == 4);
        CHECK(p.own_number("name", 9) == 9 && p.own_number("none", 9) == 9 && p.own_text("none", "x") == "x");
    }
    {  // one row alone (a testing variable)
        Graphics g;
        CHECK(apply(g, any, "aspect", "2") && g.aspect == Aspect::kWindow && !apply(g, any, "nothing", "2"));
    }
    {  // a Windows editor's file
        CHECK(!from_text("\xef\xbb\xbfvsync 0\r\n", any).graphics.vsync);
    }
    {  // RAC1's and RAC3's file: read as it is, its other rows kept
        const Preferences p = from_text(kRac1File, any);
        const Graphics& g = p.graphics;
        CHECK(g.fullscreen && g.monitor == "DELL U2720Q 27" && g.window_w == 1920 && g.window_h == 1080 && !g.vsync && g.fps_cap == 144);
        CHECK(g.render_scale == 150 && g.aspect == Aspect::kWindow && g.stretch && g.lod == 3 && g.fov == 110 && g.hud == Hud::kFit);
        CHECK(g.enhanced && g.ao == 9 && g.ao_intensity == 100 && g.texture_original);
        CHECK(p.own.size() == 6 && p.own_text("renderer") == "auto" && p.own_number("lighting_quality", 0) == 2);
    }
    {  // RAC2's
        const Game game = rac2();
        const Preferences p = from_text(kRac2File, game);
        const Graphics& g = p.graphics;
        CHECK(g.fullscreen && g.monitor == "LG HDR 4K" && g.window_w == 1600 && g.window_h == 900 && !g.vsync && g.fps_cap == 144 && g.focus_pause);
        CHECK(g.render_scale == 125 && g.aspect == Aspect::k16x9 && g.hud == Hud::kFit && g.fov == 90 && g.lod == 3);
        CHECK(g.enhanced && g.ao == 3 && g.ao_intensity == 125 && !g.texture_original && p.own_text("vibration") == "low");
    }
    {  // Deadlocked's; then written once in the engine's words, and read again
        const Game game = deadlocked();
        const Preferences p = from_text(kDeadlockedFile, game);
        const Graphics& g = p.graphics;
        CHECK(g.fullscreen && g.window_w == 1600 && g.window_h == 1200 && !g.vsync && g.focus_pause && g.render_scale == 75);
        CHECK(g.aspect == Aspect::k21x9 && p.own_number("menu_mouse", 1) == 0);
        const std::string t = to_text(p, game);
        CHECK(t == "# this machine's settings\ndisplay 1\nwindow 1600 1200\nvsync 0\nfocus_pause 1\nrender_scale 75\naspect 3\nmenu_mouse 0\n");
        CHECK(from_text(t, game).graphics == g);
        CHECK(from_text("", game).own_number("menu_mouse", 0) == 1);
    }
    {  // the file: its folder made, written whole, the old one kept when it cannot be
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "rac_settings_test", path = dir / "a" / "graphics.txt";
        fs::remove_all(dir);
        CHECK(load(path, any).graphics == Graphics{});
        Preferences p;
        p.graphics.fov = 120;
        CHECK(save(path, p, any) && file_bytes(path) == to_text(p, any) && load(path, any).graphics == p.graphics);
        CHECK(!fs::exists(path.string() + ".tmp"));
        fs::create_directories(path.string() + ".tmp");  // (the temporary file's place taken)
        p.graphics.fov = 90;
        CHECK(!save(path, p, any) && load(path, any).graphics.fov == 120);
        fs::remove_all(dir);
    }
    return finish("settings");
}

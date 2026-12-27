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
    g.scale = Scale::kWindow;
    g.defaults.graphics.render_scale = 100;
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

// graphics.txt as Deadlocked writes it: words, and a render scale in multiples of the PS2's
constexpr const char* kDeadlockedFile =
    "# this machine's settings\ndisplay fullscreen\nwindow 1600 1200\nrender_scale 3\nwidescreen 21:9\nvsync 0\nfocus_pause 1\nmenu_mouse 0\n";

Game deadlocked() {
    Game g;
    g.rows = bit(Row::kDisplay) | bit(Row::kWindow) | bit(Row::kVsync) | bit(Row::kFocusPause) | bit(Row::kRenderScale) | bit(Row::kAspect);
    g.scale = Scale::kOriginal;
    g.aspects = bit(Aspect::kOriginal) | bit(Aspect::kWindow) | bit(Aspect::k16x9) | bit(Aspect::k21x9);
    g.defaults.graphics.window_w = 1280, g.defaults.graphics.window_h = 960, g.defaults.graphics.render_scale = 1;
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
        CHECK(g.window_w == 960 && g.window_h == 720 && g.fps_cap == 120 && g.render_scale == 0 && g.aspect == Aspect::kOriginal);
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
    {  // what the render scale counts
        Game g;
        g.scale = Scale::kOriginal;
        g.defaults.graphics.render_scale = 1;
        CHECK(from_text("render_scale 0", g).graphics.render_scale == 1 && from_text("render_scale 9", g).graphics.render_scale == 4);
        g.scale = Scale::kWindow;
        CHECK(from_text("render_scale 0", g).graphics.render_scale == 50 && from_text("render_scale 110", g).graphics.render_scale == 100);
        CHECK(from_text("render_scale 0", any).graphics.render_scale == 0);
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
        CHECK(g.fullscreen && g.window_w == 1600 && g.window_h == 1200 && !g.vsync && g.focus_pause && g.render_scale == 3);
        CHECK(g.aspect == Aspect::k21x9 && p.own_number("menu_mouse", 1) == 0);
        const std::string t = to_text(p, game);
        CHECK(t == "# this machine's settings\ndisplay 1\nwindow 1600 1200\nvsync 0\nfocus_pause 1\nrender_scale 3\naspect 3\nmenu_mouse 0\n");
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

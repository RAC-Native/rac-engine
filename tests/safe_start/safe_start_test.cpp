// rac::safe_start without a window: the preferences file of a safe start, the question's choices and its picture.
#include <rac/glyphs/glyphs.h>
#include <rac/safe_start/kept_file.h>
#include <rac/safe_start/question.h>

#include <cstdio>
#include <cstring>
#include <fstream>

using namespace rac::safe_start;

namespace {
int g_failed = 0;
void check(bool ok, const std::string& what, const std::string& text = {}) {
    if (ok) return;
    ++g_failed;
    std::printf("FAILED %s\n%s\n", what.c_str(), text.c_str());
}

void files() {
    const std::string mine = "display 1\nmonitor DELL U2720Q\nwindow 2560 1440\nrender_scale 200\nrenderer vulkan\nrenderer_set 1\nfrom_a_newer_version 7\ngpu RTX 4070 Ti\ngpu_uuid ab12\n";
    const std::string safe = "display 0\nmonitor DELL U2720Q\nwindow 640 480\nrender_scale 100\nrenderer vulkan\nrenderer_set 1\ngpu RTX 4070 Ti\ngpu_uuid ab12\nfxaa 0\n";
    const auto with = [](std::string s, const std::string& a, const std::string& b) { return s.replace(s.find(a), a.size(), b); };
    KeptFile k;
    k.begin(safe, {"window"});
    check(k.merge(mine, safe) == mine, "nothing changed: the file as it is", k.merge(mine, safe));
    check(k.merge(mine, with(safe, "window 640 480", "window 801 600")) == mine, "the window's size is never written");
    std::string now = with(safe, "renderer vulkan", "renderer opengl");
    check(k.merge(mine, now) == with(mine, "renderer vulkan", "renderer opengl"), "the renderer chosen in safe mode is kept, and it alone", k.merge(mine, now));
    now = with(now, "fxaa 0", "fxaa 1");
    check(k.merge(mine, now) == with(mine, "renderer vulkan", "renderer opengl") + "fxaa 1\n", "a key the file does not have", k.merge(mine, now));
    now = with(now, "display 0", "display 1"), k.merge(mine, now), now = with(now, "display 1", "display 0");
    check(k.merge(mine, now).rfind("display 0\n", 0) == 0, "changed and put back: chosen all the same", k.merge(mine, now));
    now = with(now, "gpu RTX 4070 Ti\ngpu_uuid ab12\n", "");
    check(k.merge(mine, now).find("gpu") == std::string::npos, "a line that is no more (the GPU: Automatic)", k.merge(mine, now));
    k.begin(safe, {"window"});
    check(k.merge("", with(safe, "fxaa 0", "fxaa 1")) == "fxaa 1\n", "no file yet: what was changed alone");
    check(k.merge("display 1\r\nfxaa 0\r\n", with(safe, "fxaa 0", "fxaa 1")) == "display 1\nfxaa 1\n", "a file with Windows' line ends");
}

void question(const char* out) {
    for (const char* language : {"en", "it", "fr", "de", "es", "pl"}) {
        Question q("Ratchet & Clank", language, "OpenGL");
        check(q.selected() == Answer::kNormal, "it starts on Start normally");
        check(q.draw(960, 540) && !q.draw(960, 540), "drawn once for one choice and size");
        const std::vector<uint32_t> before = q.pixels();
        q.move(1);
        check(q.selected() == Answer::kSafe && q.draw(960, 540) && q.pixels() != before, "the other choice, another picture");
        q.move(1);
        check(q.selected() == Answer::kSafe, "down told twice is still down");
        q.move(-1);
        check(q.selected() == Answer::kNormal && q.draw(960, 540) && q.pixels() == before, "and back");
        check(q.point(480, 380, 960, 540) && q.selected() == Answer::kSafe && q.point(960, 520, 1920, 1080) && q.selected() == Answer::kNormal, "the mouse, at two sizes");
        check(!q.point(480, 20, 960, 540) && !q.point(5, 5, 0, 0) && q.selected() == Answer::kNormal, "the mouse on nothing");
        q.move(-1);
        check(q.selected() == Answer::kNormal, "and up told twice is still up");
        q.move(0);
        check(q.selected() == Answer::kSafe, "Tab: the other one");
        q.move(0);
        q.hover(480, 270, 960, 540);
        q.move(1);
        q.hover(481, 270, 960, 540);
        check(q.selected() == Answer::kSafe, "the mouse at rest on a choice leaves the keys theirs");
        q.hover(480, 380, 960, 540);
        q.hover(480, 270, 960, 540);
        check(q.selected() == Answer::kNormal, "the mouse onto another choice");
        for (const auto& [w, h] : {std::pair{1, 1}, {7, 300}, {640, 480}, {3440, 1440}}) check(q.draw(w, h) && q.pixels().size() == static_cast<std::size_t>(w) * h, "any size");
        if (out != nullptr) {
            q.move(1);
            q.draw(1920, 1080);
            std::ofstream f(std::string(out) + "/question-" + language + ".ppm", std::ios::binary);
            f << "P6\n1920 1080\n255\n";
            for (const uint32_t p : q.pixels()) f.put(static_cast<char>(p)).put(static_cast<char>(p >> 8)).put(static_cast<char>(p >> 16));
        }
    }
    const rac::glyphs::Face face(rac::glyphs::veldin());
    for (const char32_t c : std::u32string_view(U"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789àèéêçñóáíúäöüßÄÖÜÉ¿?&:,.'")) check(face.has(c), "the face has every letter of the words", std::to_string(static_cast<unsigned>(c)));
    check(face.length(U"game", 20) > face.length(U"gam", 20) && face.length(U"", 20) == 0, "a line's length");
}
}  // namespace

int main(int argc, char** argv) {
    files();
    question(argc > 1 ? argv[1] : nullptr);  // (a folder: the pictures are written there)
    std::printf(g_failed == 0 ? "safe_start: ok\n" : "safe_start: %d FAILED\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}

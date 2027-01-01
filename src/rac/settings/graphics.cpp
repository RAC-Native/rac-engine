// See graphics.h.
#include "rac/settings/graphics.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <system_error>

#include "rac/platform/platform.h"

namespace rac::settings {

namespace {

constexpr const char* kKeys[] = {"display",      "monitor", "window", "vsync", "fps_cap", "focus_pause", "render_scale", "aspect",
                                 "fit",          "hud",     "fov",    "lod",   "texture_detail",
                                 "graphics",     "ambient_occlusion", "ao_intensity"};
static_assert(std::size(kKeys) == static_cast<size_t>(Row::kCount));

constexpr std::string_view kBlank = " \t\r";

std::string_view trimmed(std::string_view s) {
    const size_t from = s.find_first_not_of(kBlank);
    return from == std::string_view::npos ? std::string_view{} : s.substr(from, s.find_last_not_of(kBlank) - from + 1);
}

// The number `s` starts with, taken off it; false (nothing taken) when there is none or it does not fit an int.
bool take_number(std::string_view& s, int& out) {
    std::string_view t = trimmed(s);
    if (!t.empty() && t[0] == '+') t.remove_prefix(1);
    const auto [end, error] = std::from_chars(t.data(), t.data() + t.size(), out);
    if (error != std::errc{}) return false;
    s = t.substr(static_cast<size_t>(end - t.data()));
    return true;
}

int nearest(std::span<const int> list, int v) {
    const auto far = [v](int a) { return std::llabs(static_cast<long long>(a) - v); };
    return *std::min_element(list.begin(), list.end(), [&](int a, int b) { return far(a) < far(b); });
}

bool window_fits(int w, int h) { return w >= kSizeMin.w && h >= kSizeMin.h && w <= kSizeMax.w && h <= kSizeMax.h; }

bool has(const Game& game, Row r) { return (game.rows & bit(r)) != 0; }
bool has(const Game& game, Aspect a) { return a <= Aspect::k21x9 && (game.aspects & bit(a)) != 0; }

std::string one_line(std::string_view s) {
    std::string out(trimmed(s));
    std::replace_if(out.begin(), out.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
    return out;
}

std::string value_text(const Graphics& g, Row r) {
    switch (r) {
        case Row::kDisplay: return std::to_string(g.fullscreen);
        case Row::kMonitor: return one_line(g.monitor);
        case Row::kWindow: return std::to_string(g.window_w) + " " + std::to_string(g.window_h);
        case Row::kVsync: return std::to_string(g.vsync);
        case Row::kFpsCap: return std::to_string(g.fps_cap);
        case Row::kFocusPause: return std::to_string(g.focus_pause);
        case Row::kRenderScale: return std::to_string(g.render_scale);
        case Row::kAspect: return std::to_string(static_cast<int>(g.aspect));
        case Row::kFit: return std::to_string(g.stretch);
        case Row::kHud: return std::to_string(static_cast<int>(g.hud));
        case Row::kFov: return std::to_string(g.fov);
        case Row::kLod: return std::to_string(g.lod);
        case Row::kTextureDetail: return std::to_string(g.texture_original);
        case Row::kGraphics: return std::to_string(g.enhanced);
        case Row::kAo: return std::to_string(g.ao);
        case Row::kAoIntensity: return std::to_string(g.ao_intensity);
        case Row::kCount: break;
    }
    return {};
}

void set_value(Graphics& g, const Game& game, Row r, std::string_view value) {
    if (r == Row::kMonitor) {
        g.monitor = one_line(value);
        return;
    }
    int a = 0;
    if (!take_number(value, a)) return;
    switch (r) {
        case Row::kDisplay: g.fullscreen = a != 0; break;
        case Row::kWindow: {
            int h = 0;
            if (!value.empty() && value[0] == 'x') value.remove_prefix(1);  // ("1280x720")
            if (take_number(value, h) && window_fits(a, h)) g.window_w = a, g.window_h = h;
            break;
        }
        case Row::kVsync: g.vsync = a != 0; break;
        case Row::kFpsCap: g.fps_cap = nearest(kFpsCaps, a); break;
        case Row::kFocusPause: g.focus_pause = a != 0; break;
        case Row::kRenderScale: g.render_scale = nearest(kRenderScales, a); break;
        case Row::kAspect:
            if (a >= 0 && a <= static_cast<int>(Aspect::k21x9) && has(game, static_cast<Aspect>(a))) g.aspect = static_cast<Aspect>(a);
            break;
        case Row::kFit: g.stretch = a != 0; break;
        case Row::kHud:
            if (a >= 0 && a <= static_cast<int>(Hud::kFit)) g.hud = static_cast<Hud>(a);
            break;
        case Row::kFov: g.fov = nearest(kFovs, a); break;
        case Row::kLod:
            if (a >= 0 && a < kLodCount) g.lod = a;
            break;
        case Row::kTextureDetail: g.texture_original = a != 0; break;
        case Row::kGraphics: g.enhanced = a != 0; break;
        case Row::kAo:
            if (a >= 0 && a < kAoModes) g.ao = a;
            break;
        case Row::kAoIntensity: g.ao_intensity = nearest(kAoIntensities, a); break;
        case Row::kMonitor:
        case Row::kCount: break;
    }
}

}  // namespace

const char* key(Row r) { return r < Row::kCount ? kKeys[static_cast<int>(r)] : ""; }

std::string Preferences::own_text(std::string_view key, std::string_view fallback) const {
    for (const Line& l : own)
        if (l.first == key) return l.second;
    return std::string(fallback);
}

int Preferences::own_number(std::string_view key, int fallback) const {
    const std::string text = own_text(key);
    std::string_view rest = text;
    int n = 0;
    return take_number(rest, n) ? n : fallback;
}

void Preferences::set_own(std::string_view key, std::string_view value) {
    for (Line& l : own)
        if (l.first == key) {
            l.second = one_line(value);
            return;
        }
    own.emplace_back(std::string(key), one_line(value));
}

Graphics clamped(Graphics g, const Game& game) {
    const Graphics& d = game.defaults.graphics;
    if (!window_fits(g.window_w, g.window_h)) g.window_w = d.window_w, g.window_h = d.window_h;
    g.fps_cap = nearest(kFpsCaps, g.fps_cap);
    g.render_scale = nearest(kRenderScales, g.render_scale);
    if (!has(game, g.aspect)) g.aspect = d.aspect;
    if (g.hud > Hud::kFit) g.hud = d.hud;
    g.fov = nearest(kFovs, g.fov);
    if (g.lod < 0 || g.lod >= kLodCount) g.lod = d.lod;
    if (g.ao < 0 || g.ao >= kAoModes) g.ao = d.ao;
    g.ao_intensity = nearest(kAoIntensities, g.ao_intensity);
    return g;
}

bool apply(Graphics& g, const Game& game, std::string_view key, std::string_view value) {
    for (int i = 0; i < static_cast<int>(Row::kCount); ++i) {
        const Row r = static_cast<Row>(i);
        if (key != kKeys[i] || !has(game, r)) continue;
        set_value(g, game, r, value);
        return true;
    }
    return false;
}

Preferences from_text(std::string_view text, const Game& game) {
    Preferences p = game.defaults;
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);  // (the mark a Windows editor may put first)
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size());
        const std::string_view line = trimmed(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.empty() || line[0] == '#') continue;
        const size_t stop = std::min(line.find_first_of(" \t="), line.size());
        const std::string_view key = line.substr(0, stop);
        std::string_view value = trimmed(line.substr(stop));
        if (!value.empty() && value[0] == '=') value = trimmed(value.substr(1));
        if (key.empty()) continue;
        if (game.old_line && game.old_line(p, key, value)) continue;
        if (!apply(p.graphics, game, key, value)) p.set_own(key, value);
    }
    p.graphics = clamped(p.graphics, game);
    return p;
}

std::string to_text(const Preferences& p, const Game& game) {
    std::string out;
    const auto line = [&out](std::string_view key, std::string_view value) {
        out += key;
        if (!value.empty()) (out += ' ') += value;
        out += '\n';
    };
    if (!game.header.empty()) line("#", one_line(game.header));
    const Graphics g = clamped(p.graphics, game);
    for (int i = 0; i < static_cast<int>(Row::kCount); ++i)
        if (const Row r = static_cast<Row>(i); has(game, r)) line(key(r), value_text(g, r));
    for (const Line& l : p.own) line(l.first, l.second);
    return out;
}

Preferences load(const std::filesystem::path& path, const Game& game) {
    std::string text;
    if (std::FILE* f = platform::open_file(path, "rb")) {
        char part[4096];
        for (size_t n; (n = std::fread(part, 1, sizeof part, f)) > 0;) text.append(part, n);
        std::fclose(f);
    }
    return from_text(text, game);
}

bool save(const std::filesystem::path& path, const Preferences& p, const Game& game) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    return platform::write_file_replace(path, to_text(p, game));
}

Size first_window(Size usable, float shape) {
    if (!(shape > 0)) shape = 4.0f / 3.0f;
    const bool known = usable.w > 0 && usable.h > 0;
    int h = known ? usable.h * 85 / 100 : 720;
    int w = static_cast<int>(std::lround(static_cast<float>(h) * shape));
    if (const int most = usable.w * 95 / 100; known && w > most) w = most, h = static_cast<int>(std::lround(static_cast<float>(w) / shape));
    return {std::max(w, kSizeMin.w), std::max(h, kSizeMin.h)};
}

Size picture_size(Size output, float aspect, bool stretch) {
    if (stretch || output.w <= 0 || output.h <= 0 || !(aspect > 0)) return output;
    const float w = static_cast<float>(output.w), h = static_cast<float>(output.h);
    if (w > h * aspect) return {static_cast<int>(std::lround(h * aspect)), output.h};
    return {output.w, static_cast<int>(std::lround(w / aspect))};
}

float render_share(int render_scale, int picture_h) {
    if (render_scale > 0) return static_cast<float>(render_scale) / 100.0f;
    return picture_h > kOriginalLines ? static_cast<float>(kOriginalLines) / static_cast<float>(picture_h) : 1.0f;
}

Size render_size(int render_scale, Size picture) {
    if (picture.w <= 0 || picture.h <= 0) return {0, 0};
    const float s = render_share(render_scale, picture.h);
    return {std::max(1, static_cast<int>(std::lround(static_cast<float>(picture.w) * s))),
            std::max(1, static_cast<int>(std::lround(static_cast<float>(picture.h) * s)))};
}

std::string render_scale_text(int render_scale, Size drawn, std::string_view original) {
    char t[48];
    std::string out(original);
    if (render_scale > 0) {
        std::snprintf(t, sizeof t, "x%d.%02d", render_scale / 100, render_scale % 100);
        out = t;
    }
    if (drawn.w > 0 && drawn.h > 0) {
        std::snprintf(t, sizeof t, " (%dx%d)", drawn.w, drawn.h);
        out += t;
    }
    return out;
}

int original_times(int render_scale, Size picture, int most, double budget) {
    if (render_scale <= 0 || picture.w <= 0 || picture.h <= 0) return 1;
    // (x1.00 covers the picture; the others take the multiple nearest to their lines, on their side of it)
    const int covers = std::clamp((picture.h - kOriginalLines / 4 + kOriginalLines - 1) / kOriginalLines, 1, most);
    const auto times = [&](int percent) {
        const long long lines = static_cast<long long>(picture.h) * percent / 100;
        const int n = static_cast<int>(std::clamp<long long>((lines + kOriginalLines / 2) / kOriginalLines, 1, most));
        return percent < 100 ? std::min(n, covers) : percent > 100 ? std::max(n, covers) : covers;
    };
    const int asked = times(render_scale);
    const double pixels = static_cast<double>(picture.w) / picture.h * kOriginalLines * kOriginalLines;  // (at one time)
    int within = covers;
    while (budget > 0 && within > 1 && pixels * within * within > budget) --within;
    if (within == covers) return asked;
    if (render_scale <= 100) return std::min(asked, within);
    const int climb = (times(200) - within) * (std::min(render_scale, 200) - 100);
    return std::min(asked, within + (climb + 99) / 100);
}

int next_render_scale(int now, int dir, const std::function<int(int)>& times) {
    constexpr int n = static_cast<int>(std::size(kRenderScales));
    const int shown = times(now);
    // (of the scales that draw the same one is offered: x1.00, else the first)
    const auto offered = [&](int i) {
        const int t = times(kRenderScales[i]);
        if (kRenderScales[i] == 100) return true;
        return t != times(100) && (i == 0 || t != times(kRenderScales[i - 1]));
    };
    int at = 0;
    for (int i = 1; i < n; ++i)
        if (std::abs(kRenderScales[i] - now) < std::abs(kRenderScales[at] - now)) at = i;
    for (int k = 0; k < n; ++k) {
        at = (at + (dir < 0 ? n - 1 : 1)) % n;
        if (offered(at) && times(kRenderScales[at]) != shown) return kRenderScales[at];
    }
    return now;
}

}  // namespace rac::settings

#include <rac/safe_start/question.h>

#include <rac/glyphs/glyphs.h>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace rac::safe_start {
namespace {

struct Words {
    const char* language;
    const char* head;
    const char* body;
    const char *normal, *normal_help;
    const char *safe, *safe_help;  // (%: the renderer)
    const char *choose, *move;
};
// (UTF-8. The first is every other language's)
const Words kWords[] = {
    {"en", "The game was not closed properly", "Last time it stopped by itself or was cut off. How do you want to start it?", "Start normally", "With your settings, as always.",
     "Safe mode", "%, 4:3, low resolution and no added effects, for this start only. Your settings stay as they are.", "Choose", "Move"},
    {"it", "Il gioco non è stato chiuso correttamente", "L'ultima volta si è fermato da solo o è stato interrotto. Come vuoi avviarlo?", "Avvia normalmente",
     "Con le tue impostazioni, come sempre.", "Modalità sicura",
     "%, 4:3, bassa risoluzione e nessun effetto aggiunto, solo per questo avvio. Le tue impostazioni restano come sono.", "Scegli", "Sposta"},
    {"fr", "Le jeu n'a pas été fermé correctement", "La dernière fois, il s'est arrêté tout seul ou a été interrompu. Comment veux-tu le lancer ?", "Lancer normalement",
     "Avec tes réglages, comme toujours.", "Mode sans échec",
     "%, 4:3, basse résolution et aucun effet ajouté, pour ce lancement seulement. Tes réglages ne changent pas.", "Choisir", "Déplacer"},
    {"de", "Das Spiel wurde nicht richtig beendet", "Beim letzten Mal ist es von selbst stehen geblieben oder wurde abgebrochen. Wie möchtest du es starten?", "Normal starten",
     "Mit deinen Einstellungen, wie immer.", "Abgesicherter Modus",
     "%, 4:3, niedrige Auflösung und keine zusätzlichen Effekte, nur für diesen Start. Deine Einstellungen bleiben, wie sie sind.", "Wählen", "Bewegen"},
    {"es", "El juego no se cerró correctamente", "La última vez se detuvo solo o fue interrumpido. ¿Cómo quieres iniciarlo?", "Iniciar normalmente",
     "Con tus ajustes, como siempre.", "Modo seguro",
     "%, 4:3, baja resolución y sin efectos añadidos, solo para este inicio. Tus ajustes se quedan como están.", "Elegir", "Mover"},
};

std::u32string wide(const std::string& s) {  // (our own text: well formed UTF-8)
    std::u32string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const int n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        char32_t v = n == 1 ? c : c & (0x7f >> n);
        for (int k = 1; k < n && i + k < s.size(); ++k) v = v << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3f);
        out += v;
        i += static_cast<std::size_t>(n);
    }
    return out;
}

constexpr uint32_t rgb(uint32_t c) { return 0xff000000u | (c & 255) << 16 | (c & 0xff00) | c >> 16; }
constexpr uint32_t kTop = 0x0b1730, kBottom = 0x050a16, kText = 0xffffff, kDim = 0xa9b8d2, kAccent = 0xffb22e, kPanel = 0x12223f, kChosen = 0x21427a, kEdge = 0x2d4570;

struct Box {
    float x, y, w, h;
    bool holds(double px, double py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
constexpr float kLeft = 72, kAcross = Question::kWidth - 2 * kLeft;
constexpr Box kChoices[] = {{kLeft, 226, kAcross, 88}, {kLeft, 330, kAcross, 114}};

}  // namespace

struct Question::Impl {
    glyphs::Face face{glyphs::veldin()};
    std::u32string title, head, body, choice[2], help[2], choose, move;
};

Question::Question(const std::string& title, const std::string& language, const std::string& renderer) : impl_(std::make_unique<Impl>()) {
    const Words* w = std::find_if(std::begin(kWords), std::end(kWords), [&language](const Words& l) { return language == l.language; });
    if (w == std::end(kWords)) w = kWords;
    std::string safe = w->safe_help;
    safe.replace(safe.find('%'), 1, renderer);
    *impl_ = {.title = wide(title), .head = wide(w->head), .body = wide(w->body), .choice = {wide(w->normal), wide(w->safe)},
              .help = {wide(w->normal_help), wide(safe)}, .choose = wide(w->choose), .move = wide(w->move)};
}
Question::~Question() = default;

namespace {
// (the picture's scale in a w x h window, and its place: the middle)
struct Fit {
    float k, x, y;
    Fit(int w, int h) : k(std::min(static_cast<float>(w) / Question::kWidth, static_cast<float>(h) / Question::kHeight)),
                        x((static_cast<float>(w) - k * Question::kWidth) / 2), y((static_cast<float>(h) - k * Question::kHeight) / 2) {}
};

// The choice at x, y of a w x h picture, -1 for none
int choice_at(double x, double y, int w, int h) {
    if (w <= 0 || h <= 0) return -1;
    const Fit f(w, h);
    for (int i = 0; i < 2; ++i)
        if (kChoices[i].holds((x - f.x) / f.k, (y - f.y) / f.k)) return i;
    return -1;
}
}  // namespace

void Question::hover(double x, double y, int w, int h) {
    const int was = std::exchange(over_, choice_at(x, y, w, h));
    if (over_ >= 0 && over_ != was) selected_ = static_cast<Answer>(over_);
}

bool Question::point(double x, double y, int w, int h) {
    const int i = choice_at(x, y, w, h);
    if (i >= 0) selected_ = static_cast<Answer>(i);
    return i >= 0;
}

bool Question::draw(int w, int h) {
    if (w <= 0 || h <= 0 || (w == w_ && h == h_ && selected_ == drawn_)) return false;
    w_ = w, h_ = h, drawn_ = selected_;
    pixels_.resize(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        const int t = y * 256 / h;
        uint32_t c = 0;
        for (int s = 0; s < 24; s += 8) c |= ((kTop >> s & 255) * (256 - t) + (kBottom >> s & 255) * t) / 256 << s;
        std::fill_n(pixels_.begin() + static_cast<std::ptrdiff_t>(y) * w, w, rgb(c));
    }
    const Fit f(w, h);
    const auto fill = [&](const Box& b, uint32_t colour) {
        const auto edge = [](float v, int top) { return std::clamp(static_cast<int>(std::lround(v)), 0, top); };
        const int x0 = edge(f.x + b.x * f.k, w), x1 = edge(f.x + (b.x + b.w) * f.k, w), y1 = edge(f.y + (b.y + b.h) * f.k, h);
        for (int y = edge(f.y + b.y * f.k, h); y < y1; ++y) std::fill(pixels_.begin() + static_cast<std::ptrdiff_t>(y) * w + x0, pixels_.begin() + static_cast<std::ptrdiff_t>(y) * w + x1, rgb(colour));
    };
    const auto line = [&](std::u32string_view text, float x, float y, float size, uint32_t colour) {
        impl_->face.write(text, pixels_.data(), w, h, f.x + x * f.k, f.y + y * f.k, size * f.k, rgb(colour));
    };
    // (broken at the spaces to `width`; a single line too long is made smaller)
    const auto text = [&](std::u32string_view t, float x, float y, float size, float width, int most, uint32_t colour) {
        const auto wrap = [&](float s) {
            std::vector<std::u32string_view> out;
            for (std::size_t at = 0; at < t.size();) {
                std::size_t end = t.size();
                while (impl_->face.length(t.substr(at, end - at), s) > width) {
                    const std::size_t space = t.rfind(U' ', end - 1);
                    if (space == std::u32string_view::npos || space <= at) break;
                    end = space;
                }
                out.push_back(t.substr(at, end - at));
                at = end + 1;
            }
            return out;
        };
        std::vector<std::u32string_view> lines = wrap(size);
        while (static_cast<int>(lines.size()) > most && size > 10) lines = wrap(size -= 1);
        for (std::size_t i = 0; i < lines.size(); ++i) line(lines[i], x, y + static_cast<float>(i) * size * 1.2f, size, colour);
    };

    fill({kLeft, 52, 40, 4}, kAccent);
    text(impl_->title, kLeft, 84, 20, kAcross, 1, kDim);
    text(impl_->head, kLeft, 134, 38, kAcross, 1, kText);
    text(impl_->body, kLeft, 172, 21, kAcross, 2, kDim);
    for (int i = 0; i < 2; ++i) {
        const Box& b = kChoices[i];
        const bool on = i == static_cast<int>(selected_);
        fill(b, on ? kAccent : kEdge);
        const float e = on ? 3.0f : 1.5f;
        fill({b.x + e, b.y + e, b.w - 2 * e, b.h - 2 * e}, on ? kChosen : kPanel);
        text(impl_->choice[i], b.x + 24, b.y + 38, 28, b.w - 48, 1, on ? kAccent : kText);
        text(impl_->help[i], b.x + 24, b.y + 66, 19, b.w - 48, 2, on ? kText : kDim);
    }
    // the buttons, for a pad; the keyboard's are the usual ones
    float x = kLeft;
    for (const auto& [button, word] : {std::pair{glyphs::Button::kCross, &impl_->choose}, {glyphs::Button::kDpadVertical, &impl_->move}}) {
        const glyphs::Icon icon = glyphs::button(button);
        const int scale = std::max(1, static_cast<int>(std::lround(f.k * 1.6f))), side = icon.width * scale;
        std::vector<uint32_t> art(static_cast<std::size_t>(side) * side);
        glyphs::draw_icon(icon, art.data(), side, scale);
        const int left = static_cast<int>(f.x + x * f.k), top = static_cast<int>(f.y + 488 * f.k) - side / 2;
        for (int j = 0; j < side; ++j)
            for (int i = 0; i < side; ++i) {
                if (left + i < 0 || left + i >= w || top + j < 0 || top + j >= h) continue;
                uint32_t& d = pixels_[static_cast<std::size_t>(top + j) * w + left + i];
                const uint32_t p = art[static_cast<std::size_t>(j) * side + i], a = std::min(p >> 24, 128u);  // (the GS's alpha: 128 is all of it)
                uint32_t out = 0xff000000u;
                for (int s = 0; s < 24; s += 8) out |= ((p >> s & 255) * a + (d >> s & 255) * (128 - a)) / 128 << s;
                d = out;
            }
        x += static_cast<float>(side) / f.k + 8;
        line(*word, x, 494, 18, kDim);
        x += impl_->face.length(*word, 18) + 32;
    }
    return true;
}

}  // namespace rac::safe_start

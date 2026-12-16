// rac/skin/skin.cpp: docs/skins.md. See skin.h.
#include <rac/skin/skin.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <utility>

namespace rac::skin {

std::uint64_t fnv1a64(const void* data, std::size_t size, std::uint64_t h) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

bool Skin::for_game(std::string_view game) const {
    if (games.empty()) return true;
    for (const std::string& g : games)
        if (g == "*" || g == game) return true;
    return false;
}

// ---- a small JSON reader: skin.json only (objects, arrays, strings, numbers, true / false / null) ----
namespace {

// one JSON value; an object's members are `keys` with `items` (a vector of the incomplete Value is allowed, a pair is not)
struct Value {
    enum class Kind : std::uint8_t { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
    bool b = false;
    double d = 0;
    std::string s;
    std::vector<std::string> keys;
    std::vector<Value> items;
    const Value* get(std::string_view key) const {
        if (kind != Kind::Object) return nullptr;
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key) return &items[i];
        return nullptr;
    }
};

class Reader {
public:
    explicit Reader(std::string_view s) : s_(s) {}
    bool document(Value& out, std::string& error) {
        if (!value(out, 0) || (space(), i_ != s_.size())) {
            error = "skin.json: not JSON (at byte " + std::to_string(i_) + ")";
            return false;
        }
        return true;
    }

private:
    std::string_view s_;
    std::size_t i_ = 0;
    void space() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
    }
    bool eat(char c) {
        space();
        if (i_ < s_.size() && s_[i_] == c) {
            ++i_;
            return true;
        }
        return false;
    }
    bool word(std::string_view w) {
        if (s_.substr(i_, w.size()) != w) return false;
        i_ += w.size();
        return true;
    }
    bool string(std::string& out) {
        if (!eat('"')) return false;
        while (i_ < s_.size() && s_[i_] != '"') {
            char c = s_[i_++];
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c == '\\') {
                if (i_ >= s_.size()) return false;
                const char e = s_[i_++];
                switch (e) {
                    case '"': case '\\': case '/': c = e; break;
                    case 'n': c = '\n'; break;
                    case 't': c = '\t'; break;
                    case 'r': c = '\r'; break;
                    case 'b': c = '\b'; break;
                    case 'f': c = '\f'; break;
                    case 'u': {  // the basic plane, as UTF-8
                        if (i_ + 4 > s_.size()) return false;
                        unsigned cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            const char h = s_[i_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= h - '0';
                            else if (h >= 'a' && h <= 'f') cp |= h - 'a' + 10;
                            else if (h >= 'A' && h <= 'F') cp |= h - 'A' + 10;
                            else return false;
                        }
                        if (cp < 0x80) out += static_cast<char>(cp);
                        else if (cp < 0x800) out += static_cast<char>(0xc0 | (cp >> 6)), out += static_cast<char>(0x80 | (cp & 0x3f));
                        else out += static_cast<char>(0xe0 | (cp >> 12)), out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)),
                             out += static_cast<char>(0x80 | (cp & 0x3f));
                        continue;
                    }
                    default: return false;
                }
            }
            out += c;
        }
        return eat('"');
    }
    bool value(Value& out, int depth) {
        if (depth > 32) return false;
        space();
        if (i_ >= s_.size()) return false;
        const char c = s_[i_];
        if (c == '{') {
            ++i_;
            out.kind = Value::Kind::Object;
            if (!eat('}')) {
                do {
                    std::string k;
                    Value v;
                    if (!string(k) || !eat(':') || !value(v, depth + 1)) return false;
                    out.keys.push_back(std::move(k));
                    out.items.push_back(std::move(v));
                } while (eat(','));
                if (!eat('}')) return false;
            }
            return true;
        }
        if (c == '[') {
            ++i_;
            out.kind = Value::Kind::Array;
            if (!eat(']')) {
                do {
                    Value v;
                    if (!value(v, depth + 1)) return false;
                    out.items.push_back(std::move(v));
                } while (eat(','));
                if (!eat(']')) return false;
            }
            return true;
        }
        if (c == '"') {
            out.kind = Value::Kind::String;
            return string(out.s);
        }
        if (word("true")) return out.kind = Value::Kind::Bool, out.b = true, true;
        if (word("false")) return out.kind = Value::Kind::Bool, true;
        if (word("null")) return true;
        const std::size_t start = i_;
        while (i_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[i_])) || s_[i_] == '-' || s_[i_] == '+' ||
                                  s_[i_] == '.' || s_[i_] == 'e' || s_[i_] == 'E'))
            ++i_;
        if (i_ == start) return false;
        const std::string num(s_.substr(start, i_ - start));
        char* end = nullptr;
        const double d = std::strtod(num.c_str(), &end);
        if (end != num.c_str() + num.size()) return false;
        out.kind = Value::Kind::Number;
        out.d = d;
        return true;
    }
};

const std::string* str(const Value* v) { return v && v->kind == Value::Kind::String ? &v->s : nullptr; }
const double* num(const Value* v) { return v && v->kind == Value::Kind::Number ? &v->d : nullptr; }

bool parse_hex(std::string_view s, std::uint64_t& out, std::size_t digits) {
    if (s.size() != digits) return false;
    out = 0;
    for (const char c : s) {
        out <<= 4;
        if (c >= '0' && c <= '9') out |= static_cast<std::uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') out |= static_cast<std::uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') out |= static_cast<std::uint64_t>(c - 'A' + 10);
        else return false;
    }
    return true;
}

// a file name in the skin's folder: no folders up, no absolute paths
bool plain_name(const std::string& s) {
    if (s.empty() || s.front() == '/' || s.front() == '\\' || s.find(':') != std::string::npos) return false;
    return s.find("..") == std::string::npos;
}

}  // namespace

bool parse_skin(std::string_view json, Skin& out, std::string& error) {
    Value root;
    if (!Reader(json).document(root, error)) return false;
    if (root.kind != Value::Kind::Object) return error = "skin.json: not an object", false;
    if (const std::string* s = str(root.get("name"))) out.name = *s;
    if (const std::string* s = str(root.get("author"))) out.author = *s;
    if (const std::string* s = str(root.get("character"))) out.character = *s;
    if (const double* d = num(root.get("slot_default"))) out.slot_default = static_cast<int>(*d);
    if (const Value* g = root.get("game")) {
        if (const std::string* s = str(g)) out.games.push_back(*s);
        else if (g->kind == Value::Kind::Array)
            for (const Value& e : g->items)
                if (const std::string* s = str(&e)) out.games.push_back(*s);
    }
    const Value* tex = root.get("textures");
    if (tex == nullptr || tex->kind != Value::Kind::Object) return error = "skin.json: no \"textures\" object", false;
    for (std::size_t ti = 0; ti < tex->keys.size(); ++ti) {
        const std::string& key = tex->keys[ti];
        const Value& val = tex->items[ti];
        TextureRecipe r;
        if (!parse_hex(key, r.texture, 16)) return error = "skin.json: texture \"" + key + "\" is not a 16-digit hash", false;
        if (const std::string* s = str(&val)) {
            r.png = *s;
        } else if (val.kind == Value::Kind::Object) {
            if (const double* d = num(val.get("scale"))) {
                if (*d < 1 || *d > 8 || *d != std::floor(*d)) return error = "skin.json: " + key + ": scale is 1..8", false;
                r.scale = static_cast<std::uint32_t>(*d);
            }
            for (const char* k : {"png", "diff", "mask", "overlay"})
                if (const std::string* s = str(val.get(k))) (k[0] == 'p' ? r.png : k[0] == 'd' ? r.diff : k[0] == 'm' ? r.mask : r.overlay) = *s;
            if (const Value* rc = val.get("recolour")) {
                if (rc->kind != Value::Kind::Array) return error = "skin.json: " + key + ": \"recolour\" is not a list", false;
                for (const Value& e : rc->items) {
                    Recolour c;
                    if (const double* d = num(e.get("region"))) c.region = static_cast<int>(*d);
                    if (const double* d = num(e.get("hue"))) c.hue = static_cast<float>(*d);
                    if (const double* d = num(e.get("sat"))) c.sat = static_cast<float>(*d);
                    if (const double* d = num(e.get("value"))) c.value = static_cast<float>(*d);
                    if (const std::string* s = str(e.get("colour"))) {
                        std::uint64_t rgb = 0;
                        if (!parse_hex(*s, rgb, 6)) return error = "skin.json: " + key + ": colour \"" + *s + "\" is not RRGGBB", false;
                        c.colour = static_cast<std::uint32_t>(rgb);
                    }
                    r.recolour.push_back(c);
                }
            }
        } else {
            return error = "skin.json: " + key + ": a file name or a recipe", false;
        }
        for (const std::string* f : {&r.png, &r.diff, &r.mask, &r.overlay})
            if (!f->empty() && !plain_name(*f)) return error = "skin.json: " + key + ": \"" + *f + "\" is not a file of the skin's folder", false;
        if (r.png.empty() && r.diff.empty() && r.recolour.empty() && r.overlay.empty())
            return error = "skin.json: " + key + ": changes nothing", false;
        if (!r.png.empty() && !r.diff.empty()) return error = "skin.json: " + key + ": both png and diff", false;
        out.textures.push_back(std::move(r));
    }
    return true;
}

// ---- recipes ----
namespace {

void to_hsv(float r, float g, float b, float& h, float& s, float& v) {
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    v = mx;
    s = mx > 0 ? d / mx : 0;
    if (d <= 0) h = 0;
    else if (mx == r) h = 60 * std::fmod((g - b) / d + 6, 6.0f);
    else if (mx == g) h = 60 * ((b - r) / d + 2);
    else h = 60 * ((r - g) / d + 4);
}
void from_hsv(float h, float s, float v, float& r, float& g, float& b) {
    h = std::fmod(std::fmod(h, 360.0f) + 360.0f, 360.0f);
    const float c = v * s, x = c * (1 - std::fabs(std::fmod(h / 60, 2.0f) - 1)), m = v - c;
    const int k = static_cast<int>(h / 60) % 6;
    const float t[6][3] = {{c, x, 0}, {x, c, 0}, {0, c, x}, {0, x, c}, {x, 0, c}, {c, 0, x}};
    r = t[k][0] + m, g = t[k][1] + m, b = t[k][2] + m;
}
std::uint32_t byte(float f) { return static_cast<std::uint32_t>(std::lround(std::clamp(f, 0.0f, 1.0f) * 255)); }

std::uint32_t recolour(std::uint32_t px, const Recolour& c) {
    float r = (px & 0xff) / 255.0f, g = ((px >> 8) & 0xff) / 255.0f, b = ((px >> 16) & 0xff) / 255.0f, h, s, v;
    to_hsv(r, g, b, h, s, v);
    if (c.colour) {
        float th, ts, tv;
        to_hsv((*c.colour >> 16 & 0xff) / 255.0f, (*c.colour >> 8 & 0xff) / 255.0f, (*c.colour & 0xff) / 255.0f, th, ts, tv);
        h = th, s = ts;
    }
    h += c.hue;
    s = std::clamp(s * c.sat, 0.0f, 1.0f);
    v = std::clamp(v * c.value, 0.0f, 1.0f);
    from_hsv(h, s, v, r, g, b);
    return byte(r) | byte(g) << 8 | byte(b) << 16 | (px & 0xff000000u);
}

}  // namespace

bool make_diff(const Image& original, const Image& painted, Image& diff, std::string& error) {
    if (original.w != painted.w || original.h != painted.h)
        return error = "the painted texture is " + std::to_string(painted.w) + "x" + std::to_string(painted.h) + ", the original " +
                       std::to_string(original.w) + "x" + std::to_string(original.h), false;
    diff = Image{original.w, original.h, std::vector<std::uint32_t>(original.rgba.size())};
    for (std::size_t i = 0; i < original.rgba.size(); ++i) {
        std::uint32_t d = 0;
        for (int c = 0; c < 32; c += 8)
            d |= ((((painted.rgba[i] >> c) & 0xff) - ((original.rgba[i] >> c) & 0xff) + 128) & 0xff) << c;
        diff.rgba[i] = d;
    }
    return true;
}

Image upscale(const Image& img, std::uint32_t k) {
    if (k <= 1) return img;
    Image out{img.w * k, img.h * k, std::vector<std::uint32_t>(static_cast<std::size_t>(img.w) * k * img.h * k)};
    for (std::uint32_t y = 0; y < out.h; ++y)
        for (std::uint32_t x = 0; x < out.w; ++x) out.rgba[static_cast<std::size_t>(y) * out.w + x] = img.rgba[static_cast<std::size_t>(y / k) * img.w + x / k];
    return out;
}

bool apply(const TextureRecipe& recipe, const Image* original, const RecipeImages& files, Image& out, std::string& error) {
    auto same_size = [&](const Image& img, const char* what) {
        if (img.w == out.w && img.h == out.h) return true;
        error = std::string(what) + " is " + std::to_string(img.w) + "x" + std::to_string(img.h) + ", the texture " + std::to_string(out.w) +
                "x" + std::to_string(out.h);
        return false;
    };
    if (!recipe.png.empty()) {
        if (files.png.rgba.empty()) return error = "no picture", false;
        out = files.png;
    } else {
        if (original == nullptr || original->rgba.empty()) return error = "the recipe needs the original texture", false;
        out = upscale(*original, recipe.scale);
        if (!recipe.diff.empty()) {
            if (!same_size(files.diff, "the diff")) return false;
            for (std::size_t i = 0; i < out.rgba.size(); ++i) {
                std::uint32_t px = 0;
                for (int c = 0; c < 32; c += 8)
                    px |= ((((out.rgba[i] >> c) & 0xff) + ((files.diff.rgba[i] >> c) & 0xff) + 128) & 0xff) << c;
                out.rgba[i] = px;
            }
        }
    }
    if (!recipe.recolour.empty()) {
        const bool masked = !recipe.mask.empty();
        if (masked && !same_size(files.mask, "the mask")) return false;
        for (std::size_t i = 0; i < out.rgba.size(); ++i) {
            const int region = masked ? static_cast<int>(files.mask.rgba[i] & 0xff) : 0;
            for (const Recolour& c : recipe.recolour)
                if (c.region < 0 || c.region == region) {
                    out.rgba[i] = recolour(out.rgba[i], c);
                    break;  // the first that names the region
                }
        }
    }
    if (!recipe.overlay.empty()) {
        if (!same_size(files.overlay, "the overlay")) return false;
        for (std::size_t i = 0; i < out.rgba.size(); ++i) {
            const std::uint32_t o = files.overlay.rgba[i], a = o >> 24;
            if (a == 0) continue;
            std::uint32_t px = out.rgba[i] & 0xff000000u;
            for (int c = 0; c < 24; c += 8) {
                const std::uint32_t d = (out.rgba[i] >> c) & 0xff, s = (o >> c) & 0xff;
                px |= ((s * a + d * (255 - a) + 127) / 255) << c;
            }
            out.rgba[i] = px;
        }
    }
    return true;
}

// ---- who wears what ----
namespace {
std::uint64_t splitmix(std::uint64_t& s) {
    std::uint64_t z = (s += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}
}  // namespace

std::vector<std::string> assign(std::span<const std::string> chosen, std::span<const Offer> available, bool multiplayer,
                                std::uint64_t seed) {
    std::vector<std::string> worn(chosen.size());
    std::set<std::string> taken;
    auto known = [&](const std::string& id) {
        return std::any_of(available.begin(), available.end(), [&](const Offer& o) { return o.id == id; });
    };
    for (std::size_t p = 0; p < chosen.size(); ++p)
        if (chosen[p] == kOriginal || (!chosen[p].empty() && known(chosen[p]))) {
            worn[p] = chosen[p];
            taken.insert(chosen[p]);
        }
    std::uint64_t rng = seed;
    if (!multiplayer || available.empty()) {
        for (std::string& w : worn)
            if (w.empty()) w = std::string(kOriginal);
        return worn;
    }
    // first the skins made for a player's number, then a random one for those left: a player earlier in the list never
    // takes a later player's own skin
    for (std::size_t p = 0; p < chosen.size(); ++p) {
        if (!worn[p].empty()) continue;
        for (const Offer& o : available)
            if (o.slot_default == static_cast<int>(p + 1) && !taken.count(o.id)) {
                worn[p] = o.id;
                taken.insert(o.id);
                break;
            }
    }
    for (std::size_t p = 0; p < chosen.size(); ++p) {
        if (!worn[p].empty()) continue;
        std::vector<const Offer*> free;
        for (const Offer& o : available)
            if (!taken.count(o.id)) free.push_back(&o);
        worn[p] = !free.empty() ? free[splitmix(rng) % free.size()]->id : available[splitmix(rng) % available.size()].id;
        taken.insert(worn[p]);
    }
    return worn;
}

// ---- the catalog ----
namespace {
bool read_file(const std::filesystem::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
}  // namespace

Catalog::Catalog(std::string game, LoadImage load) : game_(std::move(game)), load_(std::move(load)) {}

void Catalog::scan(std::span<const std::filesystem::path> roots, std::vector<std::string>& log) {
    std::vector<Skin> found;
    for (const std::filesystem::path& root : roots) {
        std::error_code ec;
        const std::filesystem::path dir = root / "skins";
        if (!std::filesystem::is_directory(dir, ec)) continue;
        std::vector<std::filesystem::path> folders;
        for (const auto& e : std::filesystem::directory_iterator(dir, ec))
            if (e.is_directory(ec)) folders.push_back(e.path());
        std::sort(folders.begin(), folders.end());
        for (const std::filesystem::path& f : folders) {
            const std::string id = f.filename().string();
            if (id == kOriginal) {
                log.push_back("[skins] " + f.string() + ": \"original\" is the game's own look, not a skin's name: skipped");
                continue;
            }
            std::string json, error;
            if (!read_file(f / "skin.json", json)) {
                log.push_back("[skins] " + f.string() + ": no skin.json: skipped");
                continue;
            }
            Skin s;
            if (!parse_skin(json, s, error)) {
                log.push_back("[skins] " + f.string() + ": " + error + ": skipped");
                continue;
            }
            if (!s.for_game(game_)) continue;
            if (std::any_of(found.begin(), found.end(), [&](const Skin& k) { return k.id == id; })) {
                log.push_back("[skins] skin " + id + " twice: " + f.string() + " ignored");
                continue;
            }
            s.id = id;
            s.dir = f;
            std::uint64_t stamp = fnv1a64(json.data(), json.size());
            bool ok = true;
            for (const TextureRecipe& r : s.textures)
                for (const std::string* name : {&r.png, &r.diff, &r.mask, &r.overlay}) {
                    if (name->empty()) continue;
                    std::string bytes;
                    if (!read_file(f / *name, bytes)) {
                        log.push_back("[skins] " + f.string() + ": " + *name + " missing: skipped");
                        ok = false;
                        break;
                    }
                    stamp = fnv1a64(bytes.data(), bytes.size(), stamp);
                }
            if (!ok) continue;
            s.stamp = stamp;
            log.push_back("[skins] " + id + " (" + (s.name.empty() ? id : s.name) + "): " + std::to_string(s.textures.size()) + " textures");
            found.push_back(std::move(s));
        }
    }
    std::lock_guard lock(mutex_);
    skins_ = std::move(found);
    made_.clear();
}

const Skin* Catalog::find(std::string_view id) const {
    for (const Skin& s : skins_)
        if (s.id == id) return &s;
    return nullptr;
}

std::vector<Offer> Catalog::offers(std::string_view character) const {
    std::vector<Offer> out;
    for (const Skin& s : skins_)
        if (s.character == character) out.push_back({s.id, s.slot_default});
    return out;
}

std::shared_ptr<const Image> Catalog::texture(const Skin& skin, std::uint64_t texture_hash, const Image* original) {
    const TextureRecipe* r = nullptr;
    for (const TextureRecipe& t : skin.textures)
        if (t.texture == texture_hash) {
            r = &t;
            break;
        }
    if (r == nullptr) return nullptr;
    const auto key = std::make_pair(skin.id, texture_hash);
    {
        std::lock_guard lock(mutex_);
        if (auto it = made_.find(key); it != made_.end()) return it->second;
    }
    RecipeImages files;
    std::string error;
    bool ok = true;
    for (auto [name, img] : {std::pair{&r->png, &files.png}, {&r->diff, &files.diff}, {&r->mask, &files.mask}, {&r->overlay, &files.overlay}})
        if (ok && !name->empty() && !load_(skin.dir / *name, *img, error)) ok = false;
    auto out = std::make_shared<Image>();
    if (ok) ok = apply(*r, original, files, *out, error);
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(texture_hash));
    std::lock_guard lock(mutex_);
    if (!ok) log_.push_back("[skins] " + skin.id + ": texture " + hex + ": " + error + ": left as it is");
    auto& slot = made_[key];
    if (!slot) slot = ok ? std::shared_ptr<const Image>(std::move(out)) : nullptr;
    return slot;
}

void Catalog::forget_textures() {
    std::lock_guard lock(mutex_);
    made_.clear();
}

std::vector<std::string> Catalog::take_log() {
    std::lock_guard lock(mutex_);
    return std::exchange(log_, {});
}

}  // namespace rac::skin

// Another installed game's content (borrow.h).
#include <rac/borrow/borrow.h>

#include <rac/content/asset_pack.h>
#include <rac/formats/mrp_textures.h>
#include <rac/net/json.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <numeric>
#include <system_error>
#include <utility>

namespace rac::borrow {

namespace fs = std::filesystem;
using formats::TextureKind;
using games::Game;

namespace {

constexpr const char* kVersion = "v1";     // of what the cache holds: another when a texture is read or written another way
constexpr std::size_t kMaxFrom = 16;       // (a want's places)
constexpr std::uintmax_t kMaxKept = 4u << 20;  // (a kept file: a texture is at most 1024 x 1024 and its mips)

// Digits alone, no sign, no zero in front
template <typename T>
bool number(std::string_view s, T& out) {
    if (s.empty() || (s.size() > 1 && s[0] == '0') || s.find_first_not_of("0123456789") != std::string_view::npos) return false;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

std::size_t slot(Game g) { return static_cast<std::size_t>(g) - 1; }

bool is_print(std::string_view s) { return s.size() == 32 && s.find_first_not_of("0123456789abcdef") == std::string_view::npos; }

std::vector<std::uint8_t> bytes_of(const formats::Texture& t) {
    std::vector<formats::Texture> one(1, t);
    one[0].index = 0;  // (its number is where it is, not what it is)
    return formats::textures_bytes(one);
}

bool read_kept(const fs::path& path, formats::Texture& out) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec || size == 0 || size > kMaxKept) return false;
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return false;
    std::vector<std::uint8_t> b(static_cast<std::size_t>(size));
    const bool whole = std::fread(b.data(), 1, b.size(), f) == b.size();
    std::fclose(f);
    std::vector<formats::Texture> one;
    std::string error;
    if (!whole || !formats::read_textures(b.data(), b.size(), "", one, error) || one.size() != 1 || one[0].mips.empty()) return false;
    out = std::move(one[0]);
    // (sizes as they were written: a file that still parses can be damaged)
    std::size_t w = out.width, h = out.height;
    if (w == 0 || h == 0 || w > 1024 || h > 1024) return false;
    for (const auto& m : out.mips) {
        if (m.size() != w * h) return false;
        w /= 2;
        h /= 2;
    }
    return true;
}

}  // namespace

std::optional<Id> parse_id(std::string_view text) {
    std::string_view parts[4];
    for (int i = 0; i < 4; ++i) {
        const std::size_t end = i < 3 ? text.find(':') : text.size();
        if (end == std::string_view::npos) return std::nullopt;
        parts[i] = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    Id id;
    const auto game = games::from_id(parts[0]);
    const std::size_t dot = parts[3].find('.');
    if (!game || !number(parts[1], id.level) || id.level > 999 || parts[2] != "texture" || dot == std::string_view::npos ||
        !number(parts[3].substr(dot + 1), id.number))
        return std::nullopt;
    id.game = *game;
    for (int k = 0; k < static_cast<int>(TextureKind::Count); ++k)
        if (parts[3].substr(0, dot) == formats::texture_kind_name(static_cast<TextureKind>(k))) {
            id.kind = static_cast<TextureKind>(k);
            return id;
        }
    return std::nullopt;
}

std::string to_string(const Id& id) {
    return std::string(games::id(id.game)) + ":" + std::to_string(id.level) + ":texture:" + formats::texture_kind_name(id.kind) + "." + std::to_string(id.number);
}

bool read_wants(std::string_view mod_json, std::vector<Want>& out, std::string& error) {
    using Kind = net::Json::Kind;
    out.clear();
    net::Json mod;
    if (!net::Json::parse(mod_json, mod) || mod.kind != Kind::kObject) {
        error = "not a JSON object";
        return false;
    }
    const net::Json& borrows = mod["borrows"];
    if (borrows.kind == Kind::kNull) return true;
    std::string wrong;
    if (borrows.kind != Kind::kObject) wrong = "not an object of names";
    for (const auto& [name, entry] : borrows.members) {
        if (!wrong.empty()) break;
        const auto say = [&, &key = name](const std::string& what) { wrong = "\"" + key + "\": " + what; };
        Want w;
        w.name = name;
        const net::Json& from = entry["from"];
        if (name.empty() || std::any_of(out.begin(), out.end(), [&](const Want& o) { return o.name == w.name; })) say("no name, or a name twice");
        else if (from.kind != Kind::kArray || from.items.empty() || from.items.size() > kMaxFrom) say("\"from\" is not a list of 1 to 16 ids");
        for (const net::Json& f : from.items) {
            if (!wrong.empty()) break;
            if (const auto id = parse_id(f.text())) w.from.push_back(*id);
            else say("\"" + std::string(f.text()) + "\" is not <game>:<level>:texture:<kind>.<number>");
        }
        const net::Json &is = entry["is"], &required = entry["required"];
        w.is = is.text();
        if (wrong.empty() && is.kind != Kind::kNull && !is_print(w.is)) say("\"is\" is not 32 hexadecimal digits in lower case");
        if (wrong.empty() && required.kind != Kind::kNull && required.kind != Kind::kBool) say("\"required\" is not true or false");
        w.required = required.flag();
        out.push_back(std::move(w));
    }
    if (wrong.empty()) return true;
    out.clear();
    error = "borrows: " + wrong;
    return false;
}

std::string print(const formats::Texture& t) {
    const std::vector<std::uint8_t> b = bytes_of(t);
    const content::ContentId c = content::content_id(b.data(), b.size());
    char hex[33];
    std::snprintf(hex, sizeof hex, "%016llx%016llx", static_cast<unsigned long long>(c.a), static_cast<unsigned long long>(c.b));
    return hex;
}

struct Store::Open {
    LevelDisc disc;
    std::string folder;  // its folder in the cache
};

Store::Store(fs::path folder, games::Places places) : folder_(std::move(folder)), places_(std::move(places)) {}
Store::~Store() = default;

std::vector<std::unique_ptr<Store::Open>>& Store::discs_of(Game g) {
    auto& v = discs_[slot(g)];
    if (std::exchange(looked_[slot(g)], true)) return v;
    for (const games::Disc& d : games::discs(g, places_)) {
        auto o = std::make_unique<Open>();
        std::string error;
        if (!o->disc.open(g, d.image, error)) {  // (a data disc may have no level)
            unread_[slot(g)] = true;
            continue;
        }
        std::string boot = d.boot;  // (from the disc: only what a folder's name may hold)
        for (char& c : boot)
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) c = '_';
        o->folder = std::string(games::id(g)) + "-" + boot.substr(0, 32) + "-" + o->disc.print();
        v.push_back(std::move(o));
    }
    return v;
}

fs::path Store::file_of(const Open& disc, const Id& id) const {
    return folder_ / kVersion / disc.folder / std::to_string(id.level) /
           (std::string("texture-") + formats::texture_kind_name(id.kind) + "." + std::to_string(id.number) + ".mrpt");
}

Why Store::try_disc(Open& o, const Id& id, const std::string& is, formats::Texture& out, std::string& detail) {
    const fs::path kept = folder_.empty() ? fs::path() : file_of(o, id);
    if (!kept.empty() && read_kept(kept, out) && (is.empty() || print(out) == is)) {
        out.index = id.number;
        return Why::kThere;
    }
    const std::vector<int> levels = o.disc.levels();
    if (std::find(levels.begin(), levels.end(), id.level) == levels.end()) return Why::kNotOnDisc;
    if (core_of_ != &o || core_ == nullptr || core_->level != id.level) {
        core_ = std::make_unique<formats::LevelCore>();
        core_of_ = &o;
        ++levels_read_;
        if (!o.disc.read_core(id.level, *core_, detail)) {
            core_.reset();
            return Why::kUnread;
        }
    }
    const auto& table = core_->textures[static_cast<std::size_t>(id.kind)];
    if (id.number >= table.size()) return Why::kNotOnDisc;
    const bool bank = id.kind == TextureKind::Particle || id.kind == TextureKind::Effect;
    if (!(bank ? formats::decode_bank_texture(*core_, id.kind, id.number, out, detail) : formats::decode_texture(*core_, table[id.number], out, detail)))
        return Why::kUnread;
    if (out.mips.empty()) return Why::kNotOnDisc;  // (named by the level, its texels in another)
    if (!is.empty() && print(out) != is) return Why::kAnother;
    if (!kept.empty()) {  // (not kept, a full disk say: read again the next time)
        std::error_code ec;
        fs::create_directories(kept.parent_path(), ec);
        const std::vector<std::uint8_t> b = bytes_of(out);
        if (!ec) platform::write_file_replace(kept, b.data(), b.size());
    }
    out.index = id.number;
    return Why::kThere;
}

std::vector<Answer> Store::get(const std::vector<Want>& wants) {
    for (std::size_t i = 0; i < 4; ++i) {  // (a game may have been installed, a disc moved, since the last time)
        discs_[i].clear();
        looked_[i] = unread_[i] = false;
    }
    std::vector<Answer> out(wants.size());
    // by game and level, so that each is read once
    std::vector<std::size_t> order(wants.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const auto key = [&](std::size_t i) { return wants[i].from.empty() ? std::pair(0, 0) : std::pair(static_cast<int>(wants[i].from[0].game), wants[i].from[0].level); };
        return key(a) < key(b);
    });
    for (const std::size_t i : order) {
        const Want& w = wants[i];
        Answer& a = out[i];
        a.name = w.name;
        std::string missing;  // the games it could come from, each named once
        bool named[4] = {};
        const char* nearest = "";
        for (const Id& id : w.from) {
            if (!std::exchange(named[slot(id.game)], true)) missing += (missing.empty() ? "" : " or ") + std::string(games::title(id.game));
            Why why = Why::kNoGame;
            auto& discs = discs_of(id.game);
            if (discs.empty()) why = unread_[slot(id.game)] ? Why::kUnread : games::installed(id.game, places_) ? Why::kNoDisc : Why::kNoGame;
            for (const auto& o : discs) {
                std::string detail;
                const Why here = try_disc(*o, id, w.is, a.texture, detail);
                if (here > why || here == Why::kThere) why = here;
                if (here == Why::kThere) break;
            }
            if (why == Why::kThere) {
                a.why = why;
                a.id = id;
                break;
            }
            if (why >= a.why) {
                a.why = why;
                nearest = games::title(id.game);
            }
        }
        if (a) continue;
        a.texture = {};
        switch (a.why) {
            case Why::kThere: break;
            case Why::kNoGame: a.said = "Needs " + missing; break;
            case Why::kNoDisc: a.said = std::string(nearest) + "'s disc image is not where it was"; break;
            case Why::kNotOnDisc: a.said = std::string("Not on this disc of ") + nearest; break;
            case Why::kUnread: a.said = std::string(nearest) + "'s disc image could not be read"; break;
            case Why::kAnother: a.said = std::string("Another version of ") + nearest + "'s disc is needed"; break;
        }
    }
    core_.reset();
    core_of_ = nullptr;
    for (auto& d : discs_) d.clear();  // (the images closed)
    return out;
}

}  // namespace rac::borrow

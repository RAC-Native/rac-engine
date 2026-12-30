#ifdef RAC_TEXTURE_PACKS
#include <rac/mods/pack_choice.h>
#endif
// The mods folder (library.h).
#include <rac/mods/library.h>

#include <rac/platform/platform.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <system_error>

namespace rac::mods {

namespace fs = std::filesystem;

namespace {
constexpr std::uintmax_t kMaxText = 1u << 20;  // (a manifest or a choices file is far smaller)

std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

bool read_text(const fs::path& path, std::string& out) {
    out.clear();
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec || size > kMaxText) return false;
    std::FILE* f = platform::open_file(path, "rb");
    if (f == nullptr) return false;
    out.resize(static_cast<std::size_t>(size));
    out.resize(std::fread(out.data(), 1, out.size(), f));
    std::fclose(f);
    if (out.starts_with("\xef\xbb\xbf")) out.erase(0, 3);
    return true;
}

// at most `max` bytes, never half a character
std::string cut(std::string_view s, std::size_t max) {
    if (s.size() > max) {
        while (max > 0 && (static_cast<unsigned char>(s[max]) & 0xc0) == 0x80) --max;
        s = s.substr(0, max);
    }
    return std::string(s);
}
}  // namespace

Choices parse_choices(std::string_view text) {
    Choices out;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.empty() || line[0] == '#') continue;
        while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const std::size_t sp = line.find_last_of(' ');
        if (sp == std::string_view::npos || sp == 0) continue;
        const std::string_view v = line.substr(sp + 1);
        if (v == "on" || v == "off" || v == "on-code")
            out[std::string(line.substr(0, sp))] = v == "off" ? Choice::kOff : v == "on" ? Choice::kOn : Choice::kOnCode;
    }
    return out;
}

std::string choices_text(const Choices& choices, std::string_view about) {
    std::string text = "# " + std::string(about) + "\n# (on-code: on, its code confirmed)\n";
    for (const auto& [folder, c] : choices) text += folder + (c == Choice::kOff ? " off\n" : c == Choice::kOn ? " on\n" : " on-code\n");
    return text;
}

bool choice_on(const Choice* wanted, bool code, bool asked) {
    if (wanted == nullptr) return !code || !asked;
    return code ? *wanted == Choice::kOnCode : *wanted != Choice::kOff;
}

bool read_manifest(Mod& mod, net::Json& manifest) {
    std::string text;
    if (!read_text(mod.dir / "mod.json", text)) {
        mod.error = "no mod.json";
        return false;
    }
    if (!net::Json::parse(text, manifest) || manifest.kind != net::Json::Kind::kObject) {
        mod.error = "mod.json is not a JSON object";
        return false;
    }
    const net::Json& name = manifest["name"];
    mod.name = name.kind == net::Json::Kind::kString ? cut(name.text(), 40) : mod.folder;
    mod.author = cut(manifest["author"].text(), 40);
    mod.version = cut(manifest["version"].text(), 16);
    mod.description = cut(manifest["description"].text(), 200);
    const net::Json& p = manifest["priority"];
    if (p.kind == net::Json::Kind::kNumber && p.number == std::floor(p.number)) mod.priority = static_cast<int>(std::clamp(p.number, -1e6, 1e6));
    return true;
}

void Library::find(Config config) {
    config_ = std::move(config);
    mods_.clear();
    std::error_code ec;
    Choices choices;
    const bool asked = !config_.choices.empty();
    if (std::string text; asked && read_text(config_.choices, text)) choices = parse_choices(text);
    std::vector<Mod> found;
    auto folders = [&](const fs::path& in, bool builds) {
        if (in.empty() || !fs::is_directory(in, ec)) return;
        for (fs::directory_iterator it(in, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e;
            Mod m;
            m.folder = utf8(it->path().filename());
#ifdef RAC_TEXTURE_PACKS
            if (!builds && !config_.game.empty()) {
                auto packs = rac::packs::discover(it->path(), {});
                if (!packs.empty()) {
                    for (auto& p : rac::packs::discover(it->path(), config_.game)) {
                        Mod pack;
                        pack.folder = std::move(p.id);
                        pack.name = std::move(p.name);
                        pack.texture_pack = std::move(p.source);
                        pack.description = "PCSX2";
                        found.push_back(std::move(pack));
                    }
                    continue;
                }
            }
#endif
            if (!it->is_directory(e) || m.folder.empty() || m.folder[0] == '.' || m.folder[0] == '_') continue;
            if (builds && std::any_of(found.begin(), found.end(), [&](const Mod& f) { return f.folder == m.folder; })) continue;
            if (!builds) m.dir = it->path();
            m.name = m.folder;
            found.push_back(std::move(m));
        }
    };
    folders(config_.mods, false);
    folders(config_.builds, true);
#ifdef RAC_TEXTURE_PACKS
    add_pack_choice(found, choices, config_.game);
#endif
    for (Mod& m : found) {
        std::error_code e;
        if (!m.texture_pack.empty()) {
            auto c = choices.find(m.folder);
            m.active = m.enabled = c != choices.end() && c->second == Choice::kOn;
            mods_.push_back(std::move(m));
            continue;
        }
        net::Json manifest;
        if (!m.dir.empty() && (config_.manifest_needed || fs::exists(m.dir / "mod.json", e))) read_manifest(m, manifest);
        const std::string_view game = manifest["game"].text();
        if (m.error.empty() && !game.empty() && !config_.game.empty() && game != config_.game) {
            m.other_game = true;
            m.error = "it is for another game (" + cut(game, 16) + ")";
        }
        if (m.error.empty()) {
            m.code = !config_.code_subtree.empty() && !m.dir.empty() && fs::is_directory(m.dir / config_.code_subtree, e);
            const auto c = choices.find(m.folder);
            m.enabled = choice_on(c == choices.end() ? nullptr : &c->second, m.code, asked);
            if (m.enabled && config_.check) m.wait = config_.check(m, manifest);
        } else {
            m.enabled = false;
        }
        m.active = m.enabled && m.wait.empty();
        mods_.push_back(std::move(m));
    }
    std::sort(mods_.begin(), mods_.end(), [](const Mod& a, const Mod& b) { return a.priority != b.priority ? a.priority > b.priority : a.folder < b.folder; });
    for (const Mod& m : mods_)
        say(m.folder + ": \"" + m.name + "\" " + (m.version.empty() ? "-" : m.version) + " by " + (m.author.empty() ? "-" : m.author) + ", priority " +
            std::to_string(m.priority) + (m.code ? ", contains code: " : ": ") +
            (m.active ? "on" : !m.error.empty() ? "not loaded: " + m.error : !m.wait.empty() ? "not loaded: " + m.wait : "off"));
}

std::size_t Library::active_count() const {
    return static_cast<std::size_t>(std::count_if(mods_.begin(), mods_.end(), [](const Mod& m) { return m.active; }));
}

void Library::set_enabled(std::size_t i, bool on) {
    if (i >= mods_.size() || !mods_[i].error.empty()) return;
    mods_[i].enabled = on;
    say(mods_[i].folder + (on ? ": on at the next start" : ": off at the next start"));
    write();
}

bool Library::restart_pending() const {
    return std::any_of(mods_.begin(), mods_.end(), [](const Mod& m) { return m.error.empty() && m.wait.empty() && m.enabled != m.active; });
}

void Library::failed(std::size_t i, std::string why) {
    if (i < mods_.size()) mods_[i].run_error = std::move(why);
}

void Library::write() const {
    if (config_.choices.empty()) return;
    std::string text;
    Choices all;
    if (read_text(config_.choices, text)) all = parse_choices(text);
    for (const Mod& m : mods_)
        if (m.error.empty())  // (one whose mod.json cannot be read is off for now, not by the player's choice)
            all[m.folder] = !m.enabled ? Choice::kOff : m.code ? Choice::kOnCode : Choice::kOn;
    std::error_code ec;
    if (config_.choices.has_parent_path()) fs::create_directories(config_.choices.parent_path(), ec);
    if (!platform::write_file_replace(config_.choices, choices_text(all, config_.about))) say("cannot write " + utf8(config_.choices));
}

}  // namespace rac::mods

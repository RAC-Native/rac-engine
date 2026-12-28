// The asset converters as Cookers (see cook_tools.h).
#include <rac/content/cook_tools.h>

#include <rac/platform/platform.h>

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace rac::content {

namespace fs = std::filesystem;

namespace {
// a path as run_quiet takes it, in UTF-8: on Windows string() is in the system's code page, and throws for a name outside it
std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}
std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

// The value after "key": in the record's one line of JSON (the engine writes it; a record it cannot read is damaged)
std::optional<std::string> field(const std::string& text, const std::string& key) {
    const std::string k = "\"" + key + "\":";
    const auto at = text.find(k);
    if (at == std::string::npos) return std::nullopt;
    auto p = at + k.size();
    while (p < text.size() && text[p] == ' ') ++p;
    if (p < text.size() && text[p] == '"') {
        const auto end = text.find('"', p + 1);
        if (end == std::string::npos) return std::nullopt;
        return text.substr(p + 1, end - p - 1);
    }
    auto end = p;
    while (end < text.size() && (text[end] == '-' || (text[end] >= '0' && text[end] <= '9'))) ++end;
    if (end == p) return std::nullopt;
    return text.substr(p, end - p);
}
}  // namespace

std::vector<std::string> tool_steps() { return {"textures", "models"}; }

// The engine's steps' versions: raise one when rac_cook.py's step or its converter changes what it writes (docs/compat.md)
ToolStep tool_step(const std::string& name) {
    if (name == "textures") return {"textures", "textures", 1};
    if (name == "models") return {"models", "models", 1};
    return {name, name, 1};
}

ToolCooker::ToolCooker(ToolStep step, fs::path tools_dir, std::string python)
    : step_(std::move(step)), tools_dir_(std::move(tools_dir)),
      python_(python.empty() ? rac::platform::python_program() : std::move(python)) {}

std::int64_t ToolCooker::version() const { return step_.version; }

std::uint64_t ToolCooker::inputs(const fs::path& mod_dir) const { return inputs_stamp(mod_dir, {step_.inputs}, {}); }

std::vector<std::string> ToolCooker::outputs() const { return {step_.name + ".json", step_.name + ".log"}; }

std::optional<BuildRecord> ToolCooker::read_record(const fs::path& build_dir) const {
    const fs::path p = build_dir / (step_.name + ".json");
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return std::nullopt;
    const std::string text = read_file(p);
    BuildRecord r;
    const auto cooker = field(text, "cooker"), version = field(text, "version"), inputs = field(text, "inputs");
    if (!cooker || *cooker != step_.name || !version || !inputs) {
        r.damaged = true;
        return r;
    }
    r.version = std::strtoll(version->c_str(), nullptr, 10);
    r.inputs = *inputs;
    return r;
}

std::string ToolCooker::check(const fs::path& mod_dir, const fs::path& build_dir) const {
    BuildWords w;
    w.record = step_.name + ".json";
    return build_check(build_dir, read_record(build_dir), version(), inputs(mod_dir), outputs(), w);
}

CookResult ToolCooker::cook(const CookRequest& r) {
    CookResult out;
    std::error_code ec;
    fs::create_directories(r.build_dir, ec);
    fs::remove(r.build_dir / (step_.name + ".json"), ec);  // (no record while it is being made: a failed cook leaves none)
    const std::uint64_t stamp = inputs(r.mod_dir);    // (the inputs as they were when the step read them)
    const int code = rac::platform::run_quiet({python_, utf8(tools_dir_ / "cook" / "rac_cook.py"), step_.name,
                                               utf8(r.mod_dir), utf8(r.build_dir), utf8(r.data_root)});
    out.log = read_file(r.build_dir / (step_.name + ".log"));
    if (code != 0) {
        if (out.log.empty()) out.log = step_.name + ": " + python_ + " could not run tools/cook/rac_cook.py (exit " + std::to_string(code) + ")\n";
        return out;
    }
    std::ofstream(r.build_dir / (step_.name + ".json"), std::ios::binary)
        << "{\"cooker\": \"" << step_.name << "\", \"version\": " << version() << ", \"inputs\": \"" << stamp_text(stamp) << "\"}\n";
    out.ok = true;
    return out;
}

}  // namespace rac::content

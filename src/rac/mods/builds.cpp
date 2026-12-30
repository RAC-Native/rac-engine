// The builds of the mods on (builds.h).
#include <rac/mods/builds.h>

#include <system_error>
#include <utility>

namespace rac::mods {

void Builds::set(const Library& library, const std::filesystem::path& builds, Disc disc, std::function<void(const std::string&)> log) {
    sectors_.set_disc_sectors(disc.sectors);
    sectors_.set_disc_reader(std::move(disc.read));
    sectors_.set_log(log);
    files_.set_log([log](content::LogLevel, const std::string& s) { if (log) log(s); }, "");
    int priority = static_cast<int>(library.list().size());
    for (const Mod& m : library.list()) {
        --priority;  // (the library's order, whatever the manifests' numbers)
        const std::filesystem::path dir = builds / std::u8string(m.folder.begin(), m.folder.end());
        std::error_code ec;
        if (!m.active || !m.texture_pack.empty() || !std::filesystem::is_directory(dir, ec)) continue;
        sectors_.add_build(dir, m.folder);
        files_.add_mount(content::Mount{m.folder, dir, priority});
        any_ = true;
    }
}

std::string Builds::file(const std::string& sub, const std::string& rel, const std::string& fallback) const {
    if (!any_) return fallback;
    const content::Resolved r = files_.resolve(sub, rel);
    return r.from != nullptr ? r.path.string() : fallback;
}

}  // namespace rac::mods

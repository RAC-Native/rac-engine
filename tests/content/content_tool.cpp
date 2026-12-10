// tests/content: rac::content driven from the command line, for the end-to-end check with a disc (test_m8.py):
//   content_tool cook <step> <mod> <build> <data root> <tools dir>     ToolCooker: the step's log, then its check ("" = usable)
//   content_tool read <iso> <lba> <sectors> <out> <build> ...          the sectors as the game would read them through the
//                                                                       builds' SectorOverlay (in load order)
//   content_tool resolve <base> <sub> <rel> <build> ...                 ContentFs: the file the game would open
#include <rac/content/content_fs.h>
#include <rac/content/cook_tools.h>
#include <rac/content/sector_overlay.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rac::content;

int main(int argc, char** argv) {
    const std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "cook" && argc == 7) {
        ToolCooker c(argv[2], argv[6]);
        const CookResult r = c.cook(CookRequest{argv[3], argv[4], argv[5]});
        std::printf("%s", r.log.c_str());
        const std::string why = c.check(argv[3], argv[4]);
        std::printf("check: %s\n", why.empty() ? "usable" : why.c_str());
        return r.ok && why.empty() ? 0 : 1;
    }
    if (cmd == "read" && argc >= 7) {
        std::ifstream iso(argv[2], std::ios::binary);
        const std::uint64_t lba = std::strtoull(argv[3], nullptr, 0), n = std::strtoull(argv[4], nullptr, 0);
        iso.seekg(0, std::ios::end);
        SectorOverlay o;
        o.set_disc_sectors(static_cast<std::uint64_t>(iso.tellg()) / 2048);
        o.set_log([](const std::string& s) { std::printf("[mods] %s\n", s.c_str()); });
        for (int i = 6; i < argc; ++i) o.add_build(argv[i], fs::path(argv[i]).filename().string());
        std::vector<char> buf(static_cast<std::size_t>(n * 2048));
        iso.seekg(static_cast<std::streamoff>(lba * 2048));
        iso.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const bool any = o.apply(lba, n, buf.data());
        std::ofstream(argv[5], std::ios::binary).write(buf.data(), static_cast<std::streamsize>(buf.size()));
        std::printf("read %llu sectors from %llu: %s\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(lba),
                    any ? "a mod's" : "the disc's");
        return 0;
    }
    if (cmd == "resolve" && argc >= 5) {
        ContentFs fs_;
        fs_.set_base(argv[2]);
        fs_.set_log([](LogLevel, const std::string& s) { std::printf("%s\n", s.c_str()); });
        for (int i = 5; i < argc; ++i) fs_.add_mount(Mount{fs::path(argv[i]).filename().string(), argv[i], argc - i});
        const Resolved r = fs_.resolve(argv[3], argv[4]);
        std::printf("%s\n%s\n", r.path.string().c_str(), r.from != nullptr ? r.from->name.c_str() : "(base)");
        return 0;
    }
    std::fprintf(stderr, "usage: see tests/content/content_tool.cpp\n");
    return 2;
}

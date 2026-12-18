// rac-pack: a setup's folder in one asset pack (rac/content/asset_pack.h), and a pack's files listed or taken out again.
//   rac-pack <folder> <file>          pack_folder: every file read back and compared before <file> is replaced; the folder stays
//   rac-pack --list <file>            name, size, content id: one line a file
//   rac-pack --get <file> <name> <out>
// Exit 0 done, 1 failed (why on stderr), 2 wrong arguments. The games' setups run it (target rac_pack, built when asked for).
#include <rac/content/asset_pack.h>

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <fstream>

int main(int argc, char** argv) {
    namespace rc = rac::content;
    std::string error;
    if (argc == 3 && std::strcmp(argv[1], "--list") == 0) {
        rc::AssetPack pack;
        if (!pack.open(argv[2], error)) return std::fprintf(stderr, "rac-pack: %s\n", error.c_str()), 1;
        for (std::size_t i = 0; i < pack.count(); ++i) {
            const rc::ContentId id = pack.id(i);
            std::printf("%.*s\t%" PRIu64 "\t%016" PRIx64 "%016" PRIx64 "\n", static_cast<int>(pack.name(i).size()), pack.name(i).data(), pack.size(i), id.a, id.b);
        }
        return 0;
    }
    if (argc == 5 && std::strcmp(argv[1], "--get") == 0) {
        rc::AssetPack pack;
        if (!pack.open(argv[2], error)) return std::fprintf(stderr, "rac-pack: %s\n", error.c_str()), 1;
        std::vector<std::uint8_t> bytes;
        if (!pack.read(argv[3], bytes)) return std::fprintf(stderr, "rac-pack: no %s in %s\n", argv[3], argv[2]), 1;
        std::ofstream out(argv[4], std::ios::binary);
        if (!out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            return std::fprintf(stderr, "rac-pack: cannot write %s\n", argv[4]), 1;
        return 0;
    }
    if (argc != 3 || argv[1][0] == '-') {
        std::fprintf(stderr, "rac-pack <folder> <file> | --list <file> | --get <file> <name> <out>\n");
        return 2;
    }
    rc::PackedFolder made;
    if (!rc::pack_folder(argv[1], argv[2], made, error)) return std::fprintf(stderr, "rac-pack: %s\n", error.c_str()), 1;
    std::printf("rac-pack: %zu files, %" PRIu64 " MB in %" PRIu64 " MB\n", made.files, made.given >> 20, made.written >> 20);
    return 0;
}

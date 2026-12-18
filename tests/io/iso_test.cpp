// tests/io/iso_test.cpp: rac::io::IsoImage on images made here: the tree, the names, SYSTEM.CNF, reads at the end, damaged tables.
// iso_test <scratch dir>
#include <rac/io/iso9660.h>
#include <rac/io/mapped_file.h>

#include <cstdio>
#include <fstream>

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("[iso] %s: %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) ++g_failed;
}

using Image = std::vector<std::uint8_t>;
void put32(Image& im, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) im[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
}
// a directory record at `at`: its extent, size, flags and name; returns its length
std::size_t record(Image& im, std::size_t at, std::uint32_t lba, std::uint32_t size, bool dir, const std::string& name) {
    const std::size_t n = (33 + name.size() + 1) & ~std::size_t{1};
    im[at] = static_cast<std::uint8_t>(n);
    put32(im, at + 2, lba);
    put32(im, at + 10, size);
    im[at + 25] = dir ? 2 : 0;
    im[at + 32] = static_cast<std::uint8_t>(name.size());
    std::memcpy(&im[at + 33], name.data(), name.size());
    return n;
}
// sectors: 16 the PVD, 20 the root, 21 G/, 22 SYSTEM.CNF, 23..24 G/LEVEL1.WAD (3000 bytes), the image 25 sectors
Image make(const std::string& cnf) {
    Image im(25 * 2048, 0);
    const std::size_t pvd = 16 * 2048;
    im[pvd] = 1;
    std::memcpy(&im[pvd + 1], "CD001", 5);
    record(im, pvd + 156, 20, 2048, true, std::string(1, '\0'));
    std::size_t at = 20 * 2048;
    at += record(im, at, 20, 2048, true, std::string(1, '\0'));
    at += record(im, at, 20, 2048, true, std::string(1, '\1'));
    at += record(im, at, 22, static_cast<std::uint32_t>(cnf.size()), false, "SYSTEM.CNF;1");
    at += record(im, at, 21, 2048, true, "G");
    record(im, 21 * 2048, 21, 2048, true, std::string(1, '\0'));
    record(im, 21 * 2048 + 34, 23, 3000, false, "LEVEL1.WAD;1");
    std::memcpy(&im[22 * 2048], cnf.data(), cnf.size());
    for (int i = 0; i < 3000; ++i) im[23 * 2048 + i] = static_cast<std::uint8_t>(i * 7);
    return im;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    namespace fs = std::filesystem;
    const fs::path dir = argv[1];
    fs::create_directories(dir);
    const Image im = make("BOOT2 = cdrom0:\\SCUS_971.99;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n");
    const fs::path path = dir / "made.iso";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(im.data()), static_cast<std::streamsize>(im.size()));

    rac::io::MappedFile mapped(path);
    for (int how = 0; how < 2; ++how) {
        rac::io::IsoImage iso;
        const bool opened = how == 0 ? iso.open(path) : iso.open(std::span<const std::byte>(mapped.data(), mapped.size()));
        check(opened, how == 0 ? "opened as a file" : "opened in memory");
        check(iso.files().size() == 2 && iso.root_names() == std::vector<std::string>{"SYSTEM.CNF", "G"}, "two files, the root's two names in order");
        const rac::io::IsoFile* f = iso.find("g\\level1.wad;1");
        check(f != nullptr && f->lba == 23 && f->size == 3000 && iso.find("G/LEVEL1.WAD") == f, "found whatever the case and the separator");
        check(iso.find("G") == nullptr && iso.find("LEVEL1.WAD") == nullptr && iso.directories() == std::set<std::string>{"G"},
              "no directory or wrong path found; the directory listed");
        std::vector<std::uint8_t> b;
        check(iso.read_file("G/LEVEL1.WAD", b) && b.size() == 3000 && b[2999] == static_cast<std::uint8_t>(2999 * 7), "a file read whole");
        check(iso.boot_file() == "SCUS_971.99" && iso.version() == "1.00", "SYSTEM.CNF's boot file and version");
        check(iso.read(24, 4096, b) && b.size() == 2048 && iso.read(25, 10, b) && b.empty(), "reads short at the image's end");
    }
    {  // damaged: a record shorter than its name, a directory past the end, no PVD
        Image bad = make("VER = 2.00\n");
        bad[20 * 2048 + 34 + 34 + 32] = 200;  // (SYSTEM.CNF's name length past its record)
        rac::io::IsoImage iso;
        check(!iso.open(std::span<const std::byte>(reinterpret_cast<const std::byte*>(bad.data()), bad.size())) && !iso.error().empty(),
              "a damaged name refused");
        Image past = make("");
        put32(past, 16 * 2048 + 156 + 2, 1000);
        check(!iso.open(std::span<const std::byte>(reinterpret_cast<const std::byte*>(past.data()), past.size())), "a root past the end refused");
        Image none = make("");
        none[16 * 2048 + 1] = 'X';
        check(!iso.open(std::span<const std::byte>(reinterpret_cast<const std::byte*>(none.data()), none.size())) &&
                  iso.error() == "not an ISO 9660 image",
              "no PVD refused");
        Image odd = make("VERSION = 9\nVER=3.10 \n");
        check(iso.open(std::span<const std::byte>(reinterpret_cast<const std::byte*>(odd.data()), odd.size())) && iso.version() == "3.10" &&
                  iso.boot_file().empty(),
              "VER told from VERSION, no BOOT2");
    }
    check(!rac::io::IsoImage().open(dir / "none.iso"), "a missing file refused");
    std::printf("[iso] %s\n", g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}

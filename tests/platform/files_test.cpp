// tests/platform: the files a player's saves and settings are (rac/platform/platform.h, rac/io):
//   files_test <scratch dir>
// Written whole or not at all, under any folder name; read by several threads at once; mapped; the reserved memory; the byte reader.
#include "check.h"

#include <rac/io/byte_reader.h>
#include <rac/io/le_bytes.h>
#include <rac/io/mapped_file.h>
#include <rac/platform/platform.h>

#include <atomic>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace platform = rac::platform;

namespace {

std::string text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
fs::path temporary(fs::path p) { return p += ".tmp"; }
std::size_t files_in(const fs::path& dir) { return static_cast<std::size_t>(std::distance(fs::directory_iterator(dir), fs::directory_iterator())); }

void written_whole(const fs::path& dir) {
    fs::create_directories(dir);
    const fs::path file = dir / "save.bin";
    CHECK(platform::write_file_replace(file, std::string("first")) && text(file) == "first");
    CHECK(platform::write_file_replace(file, std::string("2nd")) && text(file) == "2nd");  // (shorter: nothing of the old one left)
    CHECK(platform::write_file_replace(file, nullptr, 0) && fs::exists(file) && fs::file_size(file) == 0);
    std::string big(3 * 1024 * 1024 + 7, '\0');
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>(i * 2654435761u >> 24);  // (line ends and zeros among them)
    CHECK(platform::write_file_replace(file, big) && text(file) == big);
    // what a write cut short by a crash left is in nobody's way
    std::ofstream(temporary(file)) << std::string(100, 'x');
    CHECK(platform::write_file_replace(file, std::string("after a crash")) && text(file) == "after a crash");
    CHECK(files_in(dir) == 1);

    // it cannot be written: false, and what was there stays
    CHECK(!platform::write_file_replace(dir / "none" / "save.bin", std::string("x")) && !fs::exists(dir / "none"));
    fs::create_directories(temporary(file));  // (a folder where the temporary file goes)
    CHECK(!platform::write_file_replace(file, std::string("lost")) && text(file) == "after a crash");
    fs::remove(temporary(file));
    fs::create_directories(dir / "folder" / "in");  // (a folder where the file goes)
    CHECK(!platform::write_file_replace(dir / "folder", std::string("x")) && fs::is_directory(dir / "folder" / "in") && !fs::exists(temporary(dir / "folder")));
}

void read_at_once(const fs::path& dir) {
    const fs::path file = dir / "disc.iso";
    std::vector<std::uint32_t> words(1 << 18);
    for (std::size_t i = 0; i < words.size(); ++i) words[i] = static_cast<std::uint32_t>(i);
    const std::size_t bytes = words.size() * 4;
    CHECK(platform::write_file_replace(file, words.data(), bytes));
    std::FILE* f = platform::open_file(file, "rb");
    CHECK(f != nullptr);
    if (f == nullptr) return;
    platform::will_need(f, 0, bytes);
    std::atomic<int> wrong{0};
    std::vector<std::thread> readers;
    for (std::uint32_t t = 0; t < 4; ++t)
        readers.emplace_back([&, t] {
            std::uint32_t got[64], at = t * 977;
            for (int i = 0; i < 2000; ++i) {
                at = (at * 1103515245u + 12345u) % static_cast<std::uint32_t>(words.size() - 64);
                if (platform::read_at(f, std::uint64_t{at} * 4, got, sizeof got) != sizeof got || got[0] != at || got[63] != at + 63) ++wrong;
            }
        });
    for (std::thread& t : readers) t.join();
    CHECK(wrong == 0);
    std::uint8_t end[16];
    CHECK(platform::read_at(f, bytes - 6, end, sizeof end) == 6);  // (fewer at the end, then none)
    CHECK(platform::read_at(f, bytes, end, sizeof end) == 0 && platform::read_at(f, bytes + (std::uint64_t{1} << 33), end, sizeof end) == 0);
    platform::close_file(f);
    CHECK(platform::open_file(dir / "no such file", "rb") == nullptr);

    rac::io::MappedFile map(file);
    CHECK(map && map.size() == bytes && std::memcmp(map.data(), words.data(), bytes) == 0);
    CHECK(map.open(dir / "save.bin") && map.size() == text(dir / "save.bin").size());  // (another one: the first let go)
    CHECK(!map.open(dir / "no such file") && !map && map.size() == 0 && map.span().empty());
    std::ofstream(dir / "empty");
    CHECK(!map.open(dir / "empty") && !map);
    CHECK(!map.open(dir) && !map);
    map.close();
}

void reserved_memory() {
    constexpr std::size_t kWhole = std::size_t{64} << 20, kPart = std::size_t{1} << 20;
    auto* m = static_cast<unsigned char*>(platform::memory_reserve(kWhole));
    CHECK(m != nullptr && platform::memory_commit(m, kPart));
    if (m == nullptr) return;
    CHECK(m[0] == 0 && m[kPart - 1] == 0);
    std::memset(m, 0xab, kPart);
    CHECK(platform::memory_commit(m, 4 * kPart));  // (it grows in place: what was there stays, the new part is zeros)
    CHECK(m[0] == 0xab && m[kPart - 1] == 0xab && m[kPart] == 0 && m[4 * kPart - 1] == 0);
    m[4 * kPart - 1] = 1;
    platform::memory_discard(m, kPart / 2, 4 * kPart);
    CHECK(platform::memory_commit(m, 4 * kPart));
    CHECK(m[kPart / 2 - 1] == 0xab && m[kPart / 2] == 0 && m[4 * kPart - 1] == 0);
    platform::memory_discard(m, kPart, kPart);
    CHECK(platform::memory_commit(m, 0) && !platform::memory_commit(nullptr, 1));
    platform::memory_release(m, kWhole);
    platform::memory_release(nullptr, kWhole);
}

template <class F>
bool refused(F&& f) {
    try {
        f();
    } catch (const std::out_of_range&) {
        return true;
    }
    return false;
}

void byte_reader() {
    const std::vector<std::uint8_t> d = {0x01, 0x02, 0x83, 0x04, 0x05, 0x06, 0x07, 0x88, 0x09, 0x0a, 0x0b, 0x8c, 0x0d, 0x0e, 0x0f, 0x90};
    rac::io::ByteReader r(d);
    CHECK(r.u8() == 0x01 && r.u16_le() == 0x8302 && r.u8() == 0x04 && r.u32_le() == 0x88070605u && r.tell() == 8);
    CHECK(r.u64_le() == 0x900f0e0d8c0b0a09ull && r.remaining() == 0);
    CHECK(refused([&] { (void)r.u8(); }) && refused([&] { r.skip(1); }) && refused([&] { (void)r.slice(1); }));
    r.seek(12);
    CHECK(r.s32_le() < 0 && r.tell() == 16);
    r.seek(13);  // (a read past the end takes nothing)
    CHECK(refused([&] { (void)r.u32_le(); }) && refused([&] { (void)r.u64_le(); }) && r.tell() == 13 && r.u16_le() == 0x0f0e);
    CHECK(refused([&] { r.seek(17); }) && refused([&] { r.skip(~std::size_t{0}); }) && refused([&] { (void)r.slice(~std::size_t{0} - 4); }) && r.tell() == 15);
    r.seek(4);
    CHECK(r.slice(3).size() == 3 && r.tell() == 7);
    std::uint8_t w[7];
    rac::io::le_store32(w, 0x8899aabbu);
    CHECK(w[0] == 0xbb && rac::io::le32(w) == 0x8899aabbu && rac::io::le16(w + 2) == 0x8899 && rac::io::le32s(w) < 0);
    w[4] = 1, w[5] = 2, w[6] = 3;
    rac::io::swap_words32(w, sizeof w);
    CHECK(w[0] == 0x88 && w[3] == 0xbb && w[4] == 1 && w[6] == 3);  // (the tail, less than a word, left)
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::printf("files_test <scratch dir>\n"), 2;
    const fs::path root = argv[1];
    fs::remove_all(root);
    // the player's folders: spaces, accents, another alphabet, a name longer than the old Windows limit's half
    for (const char8_t* name : {u8"plain", u8"with a space & more", u8"Perch\u00e9 no", u8"\u30e9\u30c1\u30a7\u30c3\u30c8", u8"\U0001f527"}) {
        const fs::path dir = root / fs::path(name);
        written_whole(dir);
        read_at_once(dir);
    }
    reserved_memory();
    byte_reader();
    std::error_code ec;
    fs::remove_all(root, ec);
    CHECK(!ec);  // (nothing holds a file still)
    return finished("files");
}

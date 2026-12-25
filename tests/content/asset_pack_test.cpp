// tests/content: rac::content's asset pack (asset_pack.h):
//   asset_pack_test <scratch dir>                       files it makes: what comes back, what is kept once, packs that are not whole
//   asset_pack_test --pack <folder> <pack>              a game's own folder: its size in the pack, how long it takes to make and to read
#include <rac/content/asset_pack.h>
#include <rac/content/cook.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <string>

namespace fs = std::filesystem;
using namespace rac::content;
using Bytes = std::vector<std::uint8_t>;

static int g_fail = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                         \
        }                                                                     \
    } while (0)

static double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static void put(const fs::path& p, const Bytes& b) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
static Bytes whole(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}

static int pack(const fs::path& dir, const fs::path& file) {
    std::string error;
    PackedFolder made;
    const double t0 = seconds();
    if (!pack_folder(dir, file, made, error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    const double t1 = seconds();
    AssetPack p;
    if (!p.open(file, error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    const double t2 = seconds();
    Bytes b;
    std::uint64_t n = 0;
    std::map<std::pair<std::uint64_t, std::uint64_t>, int> ids;
    for (std::size_t i = 0; i < p.count(); ++i) p.read(i, b), n += b.size(), ++ids[{p.id(i).a, p.id(i).b}];
    const double t3 = seconds();
    std::printf("%zu files, %.1f MB, in a pack of %.1f MB (%.1f of pieces); %zu different files; made and checked in %.1f s, opened in %.1f ms, all read in %.2f s (%.0f MB/s)\n", made.files,
                static_cast<double>(made.given) / 1e6, static_cast<double>(fs::file_size(file)) / 1e6, static_cast<double>(made.written) / 1e6, ids.size(), t1 - t0, (t2 - t1) * 1e3, t3 - t2,
                static_cast<double>(n) / 1e6 / (t3 - t2));
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "--pack") == 0) return pack(argv[2], argv[3]);
    if (argc != 2) return std::fprintf(stderr, "asset_pack_test <scratch dir> | --pack <folder> <pack>\n"), 2;
    const fs::path dir = argv[1], in = dir / "in", file = dir / "out" / "all.pack";
    fs::remove_all(dir);
    std::mt19937 rng(7);
    const auto bytes = [&](std::size_t n) {
        Bytes b(n);
        for (auto& x : b) x = static_cast<std::uint8_t>(rng());
        return b;
    };
    // a model in 20 levels, the level's number in it; textures in files of their own order; nothing, one byte, all the same byte
    std::map<std::string, Bytes> files;
    const Bytes model = bytes(50000);
    std::vector<Bytes> textures;
    for (int i = 0; i < 30; ++i) textures.push_back(bytes(4096 + 1024 * (rng() % 8)));
    for (int l = 0; l < 20; ++l) {
        const std::string at = "level" + std::to_string(l) + "/";
        files[at + "112.model"] = model;
        files[at + "112.model"][8] = static_cast<std::uint8_t>(l);
        Bytes& t = files[at + "textures"];
        t = bytes(16);
        for (int i = 0; i < 10; ++i) {
            const Bytes& one = textures[rng() % textures.size()];
            t.insert(t.end(), one.begin(), one.end());
        }
    }
    files["none"] = {}, files["one"] = {1}, files["same"] = Bytes(100000, 7), files["level1"] = bytes(9), files["level1/a/b"] = bytes(300);
    std::error_code ec;
    files.erase("level1");  // (a folder has that name; given to the writer alone below)
    std::uint64_t given = 0;
    for (const auto& [n, b] : files) put(in / n, b), given += b.size();

    std::string error;
    PackedFolder made;
    CHECK(pack_folder(in, file, made, error));
    CHECK(made.files == files.size() && made.given == given);
    CHECK(made.written < 600000);  // (of 1.9 MB: the model once and 20 first pieces, the textures once and where they meet)
    AssetPack p;
    CHECK(p.open(file, error));
    CHECK(p.count() == files.size());
    Bytes b;
    std::size_t i = 0;
    for (const auto& [n, want] : files) {
        CHECK(p.read(n, b) && b == want);
        CHECK(p.name(i) == n && p.size(i) == want.size() && p.find(n) == i);
        CHECK(p.id(i) == content_id(want.data(), want.size()));
        ++i;
    }
    CHECK(!p.read("level1", b) && !p.read("", b) && !p.read("zzz", b) && !p.read("level1/", b));
    const auto [first, count] = p.under("level1/");
    CHECK(count == 3 && p.name(first) == "level1/112.model");
    CHECK(p.under("").second == files.size() && p.under("nothing").second == 0);

    // made again: the same pack (let go of first: Windows replaces no file that is open); a writer given up leaves nothing
    CHECK(!p.open(dir / "no such file", error) && !p.is_open());
    const Bytes kept = whole(file);
    CHECK(pack_folder(in, file, made, error) && whole(file) == kept);
    {
        AssetPackWriter w;
        CHECK(w.open(dir / "other.pack", error));
        CHECK(w.add("level1", b.data(), 0, error) && w.add("level1/x", model.data(), model.size(), error));
        CHECK(!w.add("level1", b.data(), 0, error));
        for (const char* bad : {"", "/a", "a/", "a//b", "../a", "a/..", "a\\b", "."}) CHECK(!w.add(bad, b.data(), 0, error));
    }
    CHECK(!fs::exists(dir / "other.pack") && !fs::exists(dir / "other.pack.tmp"));
    CHECK(!pack_folder(dir / "no such folder", dir / "other.pack", made, error) && !fs::exists(dir / "other.pack"));

    // packs that are not whole: cut anywhere, a byte of the header or the tables changed
    const std::uint64_t tables = [&] {
        std::uint64_t v = 0;
        for (std::size_t k = 0; k < 8; ++k) v |= std::uint64_t{kept[24 + k]} << (8 * k);
        return v;
    }();
    int refused = 0, tried = 0;
    for (int k = 0; k < 400; ++k) {
        Bytes c = kept;
        if (k % 4 == 0) c.resize(rng() % kept.size());
        else if (k % 4 == 1) c[rng() % 56] ^= static_cast<std::uint8_t>(1 + rng() % 255);
        else c[tables + rng() % (kept.size() - tables)] ^= static_cast<std::uint8_t>(1 + rng() % 255);
        if (c.size() == kept.size() && std::equal(c.begin() + 32, c.begin() + 40, kept.begin() + 32) == false) continue;  // (the files' bytes, only told)
        put(dir / "bad.pack", c);
        AssetPack q;
        ++tried, refused += !q.open(dir / "bad.pack", error) && !q.is_open();
    }
    CHECK(tried > 300 && refused == tried);
    AssetPack q;
    CHECK(!q.open(dir / "no such file", error) && !q.read("a", b));
    fs::remove_all(dir, ec);
    std::printf("asset pack: %s\n", g_fail == 0 ? "good" : "FAILED");
    return g_fail != 0;
}

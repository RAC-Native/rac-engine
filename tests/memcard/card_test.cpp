// tests/memcard: a save as a game makes it, through libmc's calls, into a player's folder: card_test <scratch dir>
// Then the same calls at random against a plain model of a card, the folder and the card compared as they go: a save never lost, never
// changed, there again at the next start.
#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/memcard.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return {}; }
}  // namespace RAC_PS2_NS
using namespace RAC_PS2_NS;
using Bytes = std::vector<uint8_t>;

namespace {

int g_failed = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), ++g_failed)))

constexpr uint32_t kName = 0x100000, kCmd = 0x100800, kOut = 0x100804, kInfo = 0x100810, kTable = 0x101000, kBuf = 0x200000;

uint32_t name(const std::string& s) {
    for (uint32_t i = 0; i <= s.size(); ++i) ee_write<uint8_t>(kName + i, i < s.size() ? static_cast<uint8_t>(s[i]) : 0);
    return kName;
}
// the command just made (`accepted`: 0) finished: its result, and that sceMcSync named it
int32_t done(int32_t accepted, int32_t cmd) {
    CHECK(accepted == 0);
    CHECK(mc_sync(0, kCmd, kOut) == 1 && ee_read<int32_t>(kCmd) == cmd);
    return ee_read<int32_t>(kOut);
}
int32_t open(const std::string& n, int32_t mode) { return done(mc_open(0, 0, name(n), mode), 2); }
int32_t shut(int32_t fd) { return done(mc_close(fd), 3); }
int32_t seek(int32_t fd, int32_t at, int32_t from) { return done(mc_seek(fd, at, from), 4); }
int32_t mkdir(const std::string& n) { return done(mc_mkdir(0, 0, name(n)), 0xb); }
int32_t erase(const std::string& n) { return done(mc_delete(0, 0, name(n)), 0xf); }
int32_t write(int32_t fd, const Bytes& d) {
    for (uint32_t i = 0; i < d.size(); ++i) ee_write<uint8_t>(kBuf + i, d[i]);
    return done(mc_write(fd, kBuf, static_cast<int32_t>(d.size())), 6);
}
int32_t read(int32_t fd, uint32_t size, Bytes& d) {
    const int32_t n = done(mc_read(fd, kBuf, static_cast<int32_t>(size)), 5);
    d.clear();
    for (int32_t i = 0; i < n; ++i) d.push_back(ee_read<uint8_t>(kBuf + static_cast<uint32_t>(i)));
    return n;
}
int32_t room() {
    done(mc_get_info(0, 0, kInfo, kInfo + 4, kInfo + 8), 1);
    return ee_read<int32_t>(kInfo + 4);
}
struct Listed {
    std::string name;
    uint32_t size;
    uint16_t kind;
};
// the entries `pattern` finds, asked for `at_once` at a time as a game does
std::vector<Listed> list(const std::string& pattern, int32_t at_once = 5) {
    std::vector<Listed> all;
    for (int32_t mode = 0;; mode = 1) {
        const int32_t n = done(mc_get_dir(0, 0, name(pattern), mode, at_once, kTable), 0xd);
        for (int32_t i = 0; i < n; ++i) {
            const uint32_t t = kTable + static_cast<uint32_t>(i) * 0x40;
            Listed l{{}, ee_read<uint32_t>(t + 0x10), ee_read<uint16_t>(t + 0x14)};
            for (uint32_t k = 0; ee_read<uint8_t>(t + 0x20 + k) != 0; ++k) l.name += static_cast<char>(ee_read<uint8_t>(t + 0x20 + k));
            all.push_back(l);
        }
        if (n < at_once) return all;
    }
}
std::string names(const std::vector<Listed>& l) {
    std::string s;
    for (const Listed& e : l) s += e.name + " ";
    return s;
}
Bytes on_disk(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
Bytes some_bytes(std::size_t n, uint32_t seed) {
    std::mt19937 r(seed);
    Bytes d(n);
    for (uint8_t& b : d) b = static_cast<uint8_t>(r());
    return d;
}

// a game's own way: the card found, its folder made, the icon and the slots written, listed, read back; then the next start
void a_save(const fs::path& card) {
    const Bytes icon = some_bytes(964, 1), slot = some_bytes(130 * 1024 + 17, 2), newer = some_bytes(130 * 1024 + 17, 3);
    CHECK(done(mc_get_info(0, 0, kInfo, 0, 0), 1) == -10 && ee_read<int32_t>(kInfo) == 0);  // no card
    CHECK(open("/GAME/icon.sys", 1) == -10 && mkdir("/GAME") == -10 && done(mc_format(0, 0), 0x10) == -10 && shut(0) == -10);
    mc_card_insert(card.string());
    CHECK(mc_card_present() && fs::is_directory(card));
    CHECK(done(mc_get_info(0, 0, kInfo, kInfo + 4, kInfo + 8), 1) == -1);  // (a card newly seen, then the same)
    CHECK(done(mc_get_info(0, 0, kInfo, kInfo + 4, kInfo + 8), 1) == 0);
    CHECK(ee_read<int32_t>(kInfo) == 2 && ee_read<int32_t>(kInfo + 4) == 8000 && ee_read<int32_t>(kInfo + 8) == 1);
    CHECK(done(mc_get_info(1, 0, kInfo, 0, 0), 1) == -10 && done(mc_open(1, 0, name("/A"), 0x203), 2) == -10);  // (the other port: never one)

    CHECK(open("/GAME/icon.sys", 0x203) == -4);  // its folder first
    CHECK(mkdir("/GAME") == 0 && mkdir("/GAME") == -4);
    int32_t fd = open("/GAME/icon.sys", 0x203);
    CHECK(fd >= 0 && write(fd, icon) == 964 && shut(fd) == 0 && shut(fd) == -4);
    fd = open("GAME/save0.bin", 0x203);  // (from the root, the current folder)
    CHECK(fd >= 0 && write(fd, slot) == static_cast<int32_t>(slot.size()) && shut(fd) == 0);
    CHECK(on_disk(card / "GAME" / "icon.sys") == icon && on_disk(card / "GAME" / "save0.bin") == slot);
    CHECK(room() == 8000 - 1 - 131 - 2);

    // saved over: opened to write, not made again, one part after another
    fd = open("/GAME/save0.bin", 2);
    Bytes got;
    CHECK(done(mc_read(fd, kBuf, 4), 5) == -5);  // (opened to write only)
    CHECK(write(fd, Bytes(newer.begin(), newer.begin() + 4096)) == 4096);
    CHECK(seek(fd, 0, 1) == 4096 && write(fd, Bytes(newer.begin() + 4096, newer.end())) == static_cast<int32_t>(newer.size()) - 4096);
    CHECK(seek(fd, 0, 2) == static_cast<int32_t>(newer.size()) && seek(fd, -5, 0) == 0);
    CHECK(shut(fd) == 0 && on_disk(card / "GAME" / "save0.bin") == newer);

    // the folder listed: its files in the order they were made
    const std::vector<Listed> all = list("/GAME/*");
    CHECK(names(all) == std::string(DOTS != 0 ? ". .. " : "") + "icon.sys save0.bin ");
    CHECK(all.back().size == newer.size() && all.back().kind == 0x8497);
    CHECK(names(list("/GAME/save?.bin")) == "save0.bin " && list("/GAME/save1.bin").empty() && names(list("/GAME/*.sys", 1)) == "icon.sys ");
    CHECK(names(list("/GAME")) == "GAME " && (list("/GAME")[0].kind & 0x20) != 0);
    CHECK(done(mc_get_dir(0, 0, name("/OTHER/*"), 0, 5, kTable), 0xd) == -4);

    // a call while one is pending is refused and changes nothing; no name, no call
    CHECK(mc_open(0, 0, name("/GAME/icon.sys"), 1) == 0);
    CHECK(mc_delete(0, 0, name("/GAME/icon.sys")) == -200 && mc_format(0, 0) == -200 && mc_write(0, kBuf, 4) == -200 && mc_close(0) == -200);
    CHECK(mc_sync(0, kCmd, kOut) == 1 && mc_sync(0, kCmd, kOut) == -1);
    fd = ee_read<int32_t>(kOut);
    CHECK(mc_open(0, 0, 0, 1) == -210 && mc_mkdir(0, 0, name("")) == -210 && mc_delete(0, 0, name("")) == -210);
    CHECK(write(fd, icon) == -5 && read(fd, 2000, got) == 964 && got == icon && read(fd, 1, got) == 0);
    CHECK(erase("/GAME/icon.sys") == -5);  // (open)
    CHECK(shut(fd) == 0 && erase("/GAME") == -6);

    // the current folder, and names that climb out of the card
    CHECK(done(mc_chdir(0, 0, name("/GAME"), 0), 0xc) == 0 && done(mc_chdir(0, 0, name("/NONE"), kInfo), 0xc) == -4);
    CHECK(ee_read<uint32_t>(kInfo) == 0x4d41472f && ee_read<uint8_t>(kInfo + 4) == 'E');  // ("/GAME")
    fd = open("save0.bin", 1);
    CHECK(fd >= 0 && shut(fd) == 0);
    CHECK(open("../../x", 0x203) == -4 && open("..\\..\\x", 0x203) == -4 && open("C:x", 0x203) == -4 && !fs::exists(card.parent_path() / "x"));
    CHECK(done(mc_chdir(0, 0, name(".."), 0), 0xc) == 0 && open("save0.bin", 1) == -4);

    // no room: refused, and what was there stays
    fd = open("/GAME/save0.bin", 2);
    CHECK(seek(fd, 7990 * 1024, 0) == 7990 * 1024 && write(fd, slot) == -3 && shut(fd) == 0);
    CHECK(on_disk(card / "GAME" / "save0.bin") == newer && mc_card_get("GAME/save0.bin") == newer);

    // the next start: a write that a crash cut short beside the save is not on the card, and the save is
    std::ofstream(card / "GAME" / "save0.bin.tmp") << "half";
    mc_reset();
    CHECK(!mc_card_present());
    mc_card_insert(card.string());
    fd = open("/GAME/save0.bin", 3);
    CHECK(read(fd, 1 << 20, got) == static_cast<int32_t>(newer.size()) && got == newer);
    CHECK(names(list("/GAME/*")) == std::string(DOTS != 0 ? ". .. " : "") + "icon.sys save0.bin ");
    CHECK(shut(fd) == 0);
    // the host's own files on it (the game's settings, a slot's picture)
    CHECK(mc_card_file_write("GAME/extra", icon) && mc_card_file_read("GAME/extra", got) && got == icon && on_disk(card / "GAME" / "extra") == icon);
    CHECK(!mc_card_file_write("NONE/extra", icon) && !mc_card_file_write("GAME", icon) && !mc_card_file_read("GAME", got) && !mc_card_file_write("../x", icon));

    // unformatted, then formatted: emptied
    CHECK(done(mc_unformat(0, 0), 0x11) == 0 && open("/GAME/save0.bin", 1) == -2 && done(mc_get_info(0, 0, kInfo, kInfo + 4, kInfo + 8), 1) == -2);
    CHECK(fs::exists(card / "GAME" / "save0.bin") && !mc_card_file_write("GAME/extra", icon));
    CHECK(done(mc_format(0, 0), 0x10) == 0 && room() == 8000 && !fs::exists(card / "GAME" / "save0.bin"));
    mc_card_remove();
    CHECK(open("/GAME/save0.bin", 1) == -10);
}

// a player's folder of any name
void any_folder(const fs::path& root) {
    for (const char8_t* n : {u8"with a space", u8"Perch\u00e9 no", u8"\u30e9\u30c1\u30a7\u30c3\u30c8"}) {
        const std::u8string u = (root / fs::path(n)).u8string();  // (as the games give it: UTF-8)
        const std::string dir(u.begin(), u.end());
        mc_reset();
        mc_card_insert(dir);
        CHECK(mkdir("/GAME") == 0);
        const int32_t fd = open("/GAME/save0.bin", 0x203);
        CHECK(write(fd, some_bytes(3000, 4)) == 3000 && shut(fd) == 0);
        CHECK(on_disk(root / fs::path(n) / "GAME" / "save0.bin") == some_bytes(3000, 4));
        mc_reset();
        mc_card_insert(dir);
        CHECK(mc_card_get("GAME/save0.bin") == some_bytes(3000, 4));
    }
}

struct Model {
    std::map<std::string, std::optional<Bytes>> all;  // (nullopt: a folder)
    struct Open {
        std::string path;
        std::size_t at;
        int32_t mode;
    };
    std::map<int32_t, Open> open;
    static std::string parent(const std::string& p) { return p.rfind('/') == std::string::npos ? "" : p.substr(0, p.rfind('/')); }
    bool folder(const std::string& p) const { return p.empty() || (all.count(p) != 0 && !all.at(p)); }
    int32_t room() const {
        std::map<std::string, int32_t> in;
        int32_t n = 8000;
        for (const auto& [p, d] : all) ++in[parent(p)], n -= d ? static_cast<int32_t>((d->size() + 1023) / 1024) : 0;
        for (const auto& [p, d] : all) n -= d ? 0 : (in[p] + 3) / 2;
        return n;
    }
};

void at_random(const fs::path& card, uint32_t seed) {
    std::mt19937 rng(seed);
    const auto pick = [&](uint32_t n) { return static_cast<uint32_t>(rng() % n); };
    fs::remove_all(card);
    mc_reset();
    mc_card_insert(card.string());
    Model m;
    const char* const kPaths[] = {"A", "B", "A/x", "A/y", "A/D", "A/D/x", "B/x", "B/save0.bin", "f"};
    for (int step = 0; step < 1500 && g_failed == 0; ++step) {
        const std::string p = kPaths[pick(std::size(kPaths))];
        const auto it = m.all.find(p);
        switch (pick(9)) {
        case 0: {
            const int32_t want = !m.folder(Model::parent(p)) || it != m.all.end() ? -4 : 0;
            CHECK(mkdir("/" + p) == want);
            if (want == 0) m.all[p] = std::nullopt;
            break;
        }
        case 1:
        case 2: {
            const int32_t mode = static_cast<int32_t>(1 + pick(3)) | (pick(2) != 0 ? 0x200 : 0);
            if (m.open.size() == 16) break;
            const int32_t fd = open("/" + p, mode);
            if (!m.folder(Model::parent(p)) || (it == m.all.end() && (mode & 0x200) == 0)) CHECK(fd == -4);
            else if (it != m.all.end() && !it->second) CHECK(fd == -5);
            else {
                CHECK(fd >= 0 && m.open.count(fd) == 0);
                if (it == m.all.end()) m.all[p] = Bytes();
                m.open[fd] = {p, 0, mode};
            }
            break;
        }
        case 3: {
            const int32_t fd = static_cast<int32_t>(pick(17));
            CHECK(shut(fd) == (m.open.count(fd) != 0 ? 0 : -4));
            m.open.erase(fd);
            break;
        }
        case 4:
        case 5: {
            if (m.open.empty()) break;
            auto o = std::next(m.open.begin(), pick(static_cast<uint32_t>(m.open.size())));
            Bytes& d = *m.all[o->second.path];
            const Bytes w = some_bytes(pick(4) == 0 ? pick(200000) : pick(3000), rng());
            const int32_t before = m.room(), wrote = write(o->first, w);
            if ((o->second.mode & 2) == 0) {
                CHECK(wrote == -5);
                break;
            }
            const std::size_t end = o->second.at + w.size();
            const int32_t grow = end <= d.size() ? 0 : static_cast<int32_t>((end + 1023) / 1024 - (d.size() + 1023) / 1024);
            if (grow > before) {
                CHECK(wrote == -3);
                break;
            }
            CHECK(wrote == static_cast<int32_t>(w.size()));
            if (end > d.size()) d.resize(end);
            std::copy(w.begin(), w.end(), d.begin() + static_cast<std::ptrdiff_t>(o->second.at));
            o->second.at = end;
            break;
        }
        case 6: {
            if (m.open.empty()) break;
            auto o = std::next(m.open.begin(), pick(static_cast<uint32_t>(m.open.size())));
            const Bytes& d = *m.all[o->second.path];
            if (pick(2) != 0) {
                const int32_t from = static_cast<int32_t>(pick(3)), by = static_cast<int32_t>(pick(400000)) - (from == 0 ? 0 : 200000);
                const int64_t base = from == 0 ? 0 : from == 1 ? static_cast<int64_t>(o->second.at) : static_cast<int64_t>(d.size());
                o->second.at = static_cast<std::size_t>(std::max<int64_t>(0, base + by));
                CHECK(seek(o->first, by, from) == static_cast<int32_t>(o->second.at));
                break;
            }
            Bytes got;
            const uint32_t size = pick(5000);
            const int32_t n = read(o->first, size, got);
            if ((o->second.mode & 1) == 0) {
                CHECK(n == -5);
                break;
            }
            const std::size_t have = std::min<std::size_t>(size, d.size() - std::min(d.size(), o->second.at));
            CHECK(n == static_cast<int32_t>(have) && (have == 0 || std::memcmp(got.data(), d.data() + o->second.at, have) == 0));
            o->second.at += have;
            break;
        }
        case 7: {
            bool open_now = false, full = false;
            for (const auto& [fd, o] : m.open) open_now |= o.path == p;
            for (const auto& [q, d] : m.all) full |= Model::parent(q) == p;
            const int32_t want = it == m.all.end() ? -4 : full ? -6 : open_now ? -5 : 0;
            CHECK(erase("/" + p) == want);
            if (want == 0) m.all.erase(p);
            break;
        }
        default: {
            if (pick(20) != 0) break;
            mc_reset();  // the game closed and started again
            mc_card_insert(card.string());
            m.open.clear();
            break;
        }
        }
        if (step % 25 != 0) continue;
        CHECK(room() == m.room());
        std::size_t found = 0;
        for (const fs::directory_entry& f : fs::recursive_directory_iterator(card)) {
            const std::string rel = f.path().lexically_relative(card).generic_string();
            ++found;
            CHECK(m.all.count(rel) != 0 && m.folder(rel) == f.is_directory());
        }
        CHECK(found == m.all.size());
        for (const auto& [q, d] : m.all) {
            if (d) CHECK(on_disk(card / q) == *d && mc_card_get(q) == *d);
        }
    }
    if (g_failed != 0) std::fprintf(stderr, "(random calls, seed %u)\n", seed);
}

// the test runs' copy of a card, put back as it was
void put_back() {
    mc_reset();
    mc_card_insert("");  // (in memory only)
    mc_card_put("A/B/x", {1, 2, 3});
    CHECK(room() == 8000 - 1 - 2 - 2 && mkdir("/A/B") == -4);
    const int32_t fd = open("/A/B/x", 3);
    CHECK(seek(fd, 1, 0) == 1);
    mc_snapshot_take();
    CHECK(write(fd, {9, 9, 9}) == 3 && shut(fd) == 0 && erase("/A/B/x") == 0);
    mc_snapshot_restore();
    Bytes got;
    CHECK(read(fd, 8, got) == 2 && got == Bytes({2, 3}));
    mc_reset();
}

// the save data made again with one slot cut short and another whole (mc_card_keep_saves): the cut one's bytes end beside the card
void cut_short(const fs::path& card) {
    const Bytes good(99264, 7), cut(5000, 8), fresh(99264, 9);
    const auto put = [](const fs::path& p, const Bytes& d) { std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size())); };
    const auto get = [](const fs::path& p) {
        std::ifstream f(p, std::ios::binary);
        return Bytes(std::istreambuf_iterator<char>(f), {});
    };
    fs::create_directories(card / "GAME");
    put(card / "GAME/save0.bin", cut);
    put(card / "GAME/save1.bin", good);
    mc_card_insert(card.string());
    mc_card_keep_saves(true);
    for (const char* n : {"/GAME/save0.bin", "/GAME/save1.bin"}) {
        const int32_t fd = open(n, 0x203);
        CHECK(fd >= 0 && write(fd, fresh) == static_cast<int32_t>(fresh.size()) && shut(fd) == 0);
    }
    CHECK(get(card / "GAME/save0.bin") == fresh && get(card / "GAME/save1.bin") == good);
    CHECK(get(fs::path(card.string() + "-backup") / "GAME-cut/save0.bin") == cut);
    mc_card_keep_saves(false);
    mc_reset();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::printf("card_test <scratch dir>\n"), 2;
    init_memory();
    fs::remove_all(argv[1]);
    fs::create_directories(argv[1]);
    const fs::path root = fs::absolute(argv[1]);
    rac::platform::set_environment("RAC9_MEMCARD_DIR", (root / "own").string());
    CHECK(mc_default_card_dir() == (root / "own").string());
    a_save(root / "card");
    any_folder(root);
    cut_short(root / "cut");
    for (uint32_t seed = 1; seed <= 6; ++seed) at_random(root / "random", seed);
    put_back();
    fs::remove_all(root);
    std::printf("memcard: %s\n", g_failed == 0 ? "ok" : "FAILED");
    return g_failed != 0;
}

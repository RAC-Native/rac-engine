// The memory card's stand-in (rac/ps2/memcard.h) over a host directory, and a folder of another place shown on it: read by the game's
// calls, never written back there nor to the card's own directory, and none of the card's room taken (run.sh gives an empty folder).
#include <rac/platform/host_time.h>
#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/memcard.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;
namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return "/nonexistent"; }
}  // namespace RAC_PS2_NS
namespace rac::platform {  // what memcard.cpp calls of the platform
fs::path data_dir() { return {}; }
static std::string g_locked;  // a file of this name cannot be opened to be read (another program holds it), whoever runs the test
std::FILE* open_file(const fs::path& p, const char* mode) { return *mode == 'r' && p.filename() == g_locked ? nullptr : std::fopen(p.c_str(), mode); }
bool sync_file(std::FILE* f) { return std::fflush(f) == 0; }
bool local_time(std::time_t t, std::tm* out) { return localtime_r(&t, out) != nullptr; }
}  // namespace rac::platform
using namespace RAC_PS2_NS;

static int g_bad = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "memcard_test.cpp:%d: %s\n", __LINE__, #x), ++g_bad)))

static constexpr uint32_t kName = 0x100000, kOut = 0x100100, kBuf = 0x101000;
static uint32_t name(const char* s) {
    for (uint32_t i = 0; i <= std::strlen(s); ++i) ee_write<uint8_t>(kName + i, static_cast<uint8_t>(s[i]));
    return kName;
}
static int32_t result() {
    mc_sync(0, 0, kOut);
    return ee_read<int32_t>(kOut);
}
static int32_t room() {
    mc_get_info(0, 0, 0, kOut + 8, 0);
    result();
    return ee_read<int32_t>(kOut + 8);
}
static int32_t open(const char* n, int32_t mode) { return mc_open(0, 0, name(n), mode), result(); }
static int32_t erase(const char* n) { return mc_delete(0, 0, name(n)), result(); }
static std::string text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

int main(int, char** argv) {
    init_memory();
    const fs::path card = fs::path(argv[1]) / "card", other = fs::path(argv[1]) / "other";
    fs::create_directories(card / "OWN");
    std::ofstream(card / "OWN/A") << std::string(3000, 'a');
    std::ofstream(other / "SAVE") << "another game's";
    std::ofstream(other / "BIG") << std::string(5000 * 1024, 'b');

    CHECK(!mc_card_show_folder(other.string(), "OTHER"));  // no card
    mc_card_insert(card.string());
    CHECK(room() == 8000 - 3 - 2);  // (the file's 3 KB; the directory's entry with "." and "..", two to a KB)
    CHECK(!mc_card_show_folder(other.string(), "OWN"));  // the card's own wins
    CHECK(!mc_card_show_folder((other / "none").string(), "OTHER"));
    CHECK(!mc_card_show_folder(other.string(), "A/B"));
    CHECK(mc_card_show_folder(other.string(), "OTHER"));
    CHECK(!mc_card_show_folder(other.string(), "OTHER"));
    CHECK(room() == 8000 - 3 - 2);

    // read through the game's calls
    int32_t fd = open("/OTHER/SAVE", 1);
    CHECK(fd >= 0);
    CHECK((mc_read(fd, kBuf, 64), result()) == 14);
    CHECK(ee_read<uint8_t>(kBuf) == 'a');
    mc_close(fd), result();

    // written, made and deleted: in memory only
    fd = open("/OTHER/SAVE", 2);
    ee_write<uint8_t>(kBuf, 'X');
    CHECK((mc_write(fd, kBuf, 1), result()) == 1);
    mc_close(fd), result();
    CHECK(mc_card_get("OTHER/SAVE")[0] == 'X');
    fd = open("/OTHER/NEW", 0x203);
    mc_close(fd), result();
    CHECK((mc_mkdir(0, 0, name("/OTHER/DIR")), result()) == 0);
    CHECK(erase("/OTHER/BIG") == 0);
    CHECK(text(other / "SAVE") == "another game's");
    CHECK(fs::exists(other / "BIG") && !fs::exists(other / "NEW") && !fs::exists(other / "DIR"));
    CHECK(!fs::exists(card / "OTHER"));

    // the same of files given in place of a folder
    CHECK(!mc_card_show_files("OWN", {{"F", {1}}}) && !mc_card_show_files("GIVEN", {}) && !mc_card_show_files("A/B", {{"F", {1}}}));
    CHECK(mc_card_show_files("GIVEN", {{"F", {'f', 'g'}}, {"G", std::vector<uint8_t>(9000)}}));
    CHECK(room() == 8000 - 3 - 2);
    fd = open("/GIVEN/F", 3);
    CHECK((mc_read(fd, kBuf, 64), result()) == 2 && ee_read<uint8_t>(kBuf + 1) == 'g');
    CHECK((mc_write(fd, kBuf, 1), result()) == 1);
    mc_close(fd), result();
    CHECK(erase("/GIVEN/G") == 0 && !fs::exists(card / "GIVEN"));
    ee_write<uint8_t>(kBuf, 'X');

    // the card's own folder still goes to its directory, a longer name that starts the same too
    fd = open("/OWN/A", 2);
    CHECK((mc_write(fd, kBuf, 1), result()) == 1);
    mc_close(fd), result();
    CHECK(text(card / "OWN/A")[0] == 'X');
    CHECK((mc_mkdir(0, 0, name("/OTHER2")), result()) == 0);
    CHECK(fs::exists(card / "OTHER2"));

    // the saves told to whom asked (mc_card_on_save): one loaded, not one listed; written; deleted; only the card's own save<N>.bin
    std::string told;
    mc_card_on_save([&told, &card](SaveEvent what, const std::string& p, const fs::path& host) {
        told += (what == SaveEvent::kLoaded ? "L " : what == SaveEvent::kWritten ? "W " : "D ") + p + (host == card / p ? ";" : " ?;");
    });
    for (uint32_t i = 0; i < 0x40; ++i) ee_write<uint8_t>(kBuf + i, i == 0 ? 0x10 : 0);  // (a first block of 0x10 bytes from +8)
    for (const char* n : {"/OWN/save0.bin", "/OWN/save.bin", "/OWN/save1x.bin", "/OWN/icon.sys", "/OTHER/save0.bin", "/save0.bin"}) {
        fd = open(n, 0x203);
        CHECK(told.empty() || std::string(n) != "/OWN/save0.bin");
        CHECK((mc_write(fd, kBuf, 0x20), result()) == 0x20 && (mc_write(fd, kBuf, 0x20), result()) == 0x20);
        mc_close(fd), result();
    }
    CHECK(told == "W OWN/save0.bin;");
    told.clear();
    fd = open("/OWN/save0.bin", 1);  // (listed: its first block; then loaded, in parts)
    mc_read(fd, kBuf, 0x18), result();
    mc_close(fd), result();
    CHECK(told.empty());
    fd = open("/OWN/save0.bin", 1);
    mc_read(fd, kBuf, 0x18), result();
    mc_read(fd, kBuf, 0x28), result();
    mc_seek(fd, 0, 0), result();
    CHECK(told.empty());
    mc_close(fd), result();
    CHECK(told == "L OWN/save0.bin;");
    fd = open("/OWN/save0.bin", 1);  // (only opened)
    mc_close(fd), result();
    CHECK(erase("/OWN/save0.bin") == 0 && erase("/OWN/save0.bin") != 0 && erase("/OTHER/save0.bin") == 0);
    CHECK(told == "L OWN/save0.bin;D OWN/save0.bin;");
    mc_card_on_save({});
    for (const char* n : {"/OWN/save.bin", "/OWN/save1x.bin", "/OWN/icon.sys", "/save0.bin"}) CHECK(erase(n) == 0);
    ee_write<uint8_t>(kBuf, 'X');

    // a write the host cannot make (the directory read-only): the game hears of it, the card and the file keep the old data
    fd = open("/OWN/A", 2);
    fs::permissions(card / "OWN", fs::perms::owner_read | fs::perms::owner_exec);
    ee_write<uint8_t>(kBuf, 'Y');
    CHECK((mc_write(fd, kBuf, 1), result()) == -5);
    CHECK(mc_card_get("OWN/A")[0] == 'X' && mc_card_get("OWN/A").size() == 3000);
    CHECK(text(card / "OWN/A")[0] == 'X');
    std::vector<uint8_t> got;
    CHECK(open("/OWN/NEW", 0x203) == -5 && !mc_card_file_read("OWN/NEW", got));
    CHECK((mc_mkdir(0, 0, name("/OWN/DIR")), result()) == -5 && open("/OWN/DIR/F", 0x203) == -4);
    CHECK(!mc_card_file_write("OWN/A", {'Z'}) && mc_card_get("OWN/A")[0] == 'X');
    fs::permissions(card / "OWN", fs::perms::owner_all);
    mc_close(fd), result();
    // names the host would read as its own paths
    CHECK(open("/OWN/a\\b", 0x203) == -4 && open("/C:x", 0x203) == -4);

    // inserted again: only its own
    mc_card_insert(card.string());
    CHECK(mc_card_get("OTHER/SAVE").empty() && mc_card_get("OWN/A").size() == 3000);

    // a save's date is its file's, to the second (a file set to a whole second was shown a second early now and then)
    for (int i = 0; i < 200; ++i) {
        const std::time_t at = 1700000000 + i * 86399;
        fs::last_write_time(card / "OWN/A", rac::platform::file_time_of(at));
        mc_card_insert(card.string());
        std::tm tm{};
        rac::platform::local_time(at, &tm);
        CHECK((mc_get_dir(0, 0, name("/OWN/A"), 0, 1, kBuf), result()) == 1);
        const bool same = ee_read<uint8_t>(kBuf + 9) == tm.tm_sec && ee_read<uint8_t>(kBuf + 10) == tm.tm_min && ee_read<uint8_t>(kBuf + 11) == tm.tm_hour &&
                          ee_read<uint8_t>(kBuf + 12) == tm.tm_mday;
        CHECK(same);
        if (!same) break;
    }

    // a save the host cannot read at the insert: shown with its size, never written over, deleted or formatted away
    fs::create_directories(card / "HELD");
    std::ofstream(card / "HELD/S") << "a good save";
    std::ofstream(card / "HELD/T") << "another";
    rac::platform::g_locked = "S";
    mc_card_insert(card.string());
    CHECK((mc_get_dir(0, 0, name("/HELD/S"), 0, 1, kBuf), result()) == 1 && ee_read<uint32_t>(kBuf + 0x10) == 11);
    fd = open("/HELD/S", 0x203);
    CHECK(fd >= 0 && (mc_read(fd, kBuf, 64), result()) == 0);
    CHECK((mc_write(fd, kBuf, 1), result()) == -5);
    mc_close(fd), result();
    CHECK(erase("/HELD/S") == -5 && !mc_card_file_write("HELD/S", {'Z'}) && !mc_card_file_read("HELD/S", got));
    CHECK(mc_card_get("HELD/T").size() == 7);
    CHECK((mc_format(0, 0), result()) == -5);
    CHECK(text(card / "HELD/S") == "a good save" && !fs::exists(card / "HELD/T"));
    // let go: read when it is opened, and a save again
    rac::platform::g_locked.clear();
    fd = open("/HELD/S", 3);
    CHECK((mc_read(fd, kBuf, 64), result()) == 11);
    CHECK((mc_seek(fd, 0, 0), result()) == 0);
    ee_write<uint8_t>(kBuf, 'A');
    CHECK((mc_write(fd, kBuf, 1), result()) == 1);
    mc_close(fd), result();
    CHECK(text(card / "HELD/S") == "A good save");

    // a game's folder that is a link: its saves are the card's; one further down is not followed (it could lead back up)
    fs::create_directories(fs::path(argv[1]) / "cloud/SUB");
    std::ofstream(fs::path(argv[1]) / "cloud/S") << "kept elsewhere";
    fs::create_directory_symlink(fs::path(argv[1]) / "cloud", card / "LINK");
    fs::create_directory_symlink(card, fs::path(argv[1]) / "cloud/UP");
    fs::create_directory_symlink(card, card / "SELF");
    mc_card_insert(card.string());
    CHECK(mc_card_get("LINK/S") == std::vector<uint8_t>({'k', 'e', 'p', 't', ' ', 'e', 'l', 's', 'e', 'w', 'h', 'e', 'r', 'e'}));
    CHECK((mc_mkdir(0, 0, name("/LINK/SUB")), result()) == -4 && (mc_mkdir(0, 0, name("/LINK/SUB/NEW")), result()) == 0);
    CHECK(mc_card_get("SELF/HELD/S").size() == 11 && mc_card_get("LINK/UP/HELD/S").empty() && mc_card_get("SELF/LINK/S").empty());
    fs::remove(card / "SELF"), fs::remove(card / "LINK");

    // a delete the host cannot make: the file stays on the card; a folder with a write that never finished in it goes
    mc_card_insert(card.string());
    fs::permissions(card / "HELD", fs::perms::owner_read | fs::perms::owner_exec);
    CHECK(erase("/HELD/S") == -5 && mc_card_get("HELD/S").size() == 11);
    fs::permissions(card / "HELD", fs::perms::owner_all);
    CHECK(erase("/HELD/S") == 0 && !fs::exists(card / "HELD/S"));
    std::ofstream(card / "HELD/S.tmp") << "half";
    CHECK(erase("/HELD") == 0 && !fs::exists(card / "HELD"));

    // the save data made again (mode 0x203) with the first slot gone, or cut short: the slots that hold a save stay (mc_card_keep_saves),
    // a save into a slot (mode 2) is a save as ever
    const auto put = [&](const char* n, int32_t mode, const std::string& what) {
        const int32_t f = open(n, mode);
        for (uint32_t i = 0; i < what.size(); ++i) ee_write<uint8_t>(kBuf + i, static_cast<uint8_t>(what[i]));
        const int32_t first = (mc_write(f, kBuf, 4), result()), rest = (mc_write(f, kBuf + 4, static_cast<int32_t>(what.size()) - 4), result());
        mc_close(f), result();
        return f >= 0 && first == 4 && rest == static_cast<int32_t>(what.size()) - 4;
    };
    for (const char* const first : {"", "short"}) {
        for (const bool keep : {false, true}) {
            fs::remove_all(card / "GAME");
            fs::create_directories(card / "GAME");
            for (const char* n : {"save1.bin", "save2.bin"}) std::ofstream(card / "GAME" / n) << "a good save, " << n;
            if (*first != 0) std::ofstream(card / "GAME/save0.bin") << first;
            mc_card_insert(card.string());
            mc_card_keep_saves(keep);
            std::string made;  // (mc_card_on_save: a save left as it is was not written)
            mc_card_on_save([&made](SaveEvent what, const std::string& p, const fs::path&) { made += (what == SaveEvent::kWritten ? "W " : "? ") + p + ";"; });
            for (const char* n : {"/GAME/save0.bin", "/GAME/save1.bin", "/GAME/save2.bin"}) CHECK(put(n, 0x203, "the default save"));
            mc_card_on_save({});
            CHECK(made == (keep ? "W GAME/save0.bin;" : "W GAME/save0.bin;W GAME/save1.bin;W GAME/save2.bin;"));
            CHECK(text(card / "GAME/save0.bin") == "the default save");
            CHECK(text(card / "GAME/save1.bin") == (keep ? "a good save, save1.bin" : "the default savee1.bin"));
            CHECK(text(card / "GAME/save2.bin") == (keep ? "a good save, save2.bin" : "the default savee2.bin"));
            if (!keep) continue;
            const int32_t f = open("/GAME/save1.bin", 1);  // (the game finds the save there)
            CHECK((mc_read(f, kBuf, 64), result()) == 22 && ee_read<uint8_t>(kBuf) == 'a');
            mc_close(f), result();
            CHECK(put("/GAME/save1.bin", 2, "a newer save by the game"));
            CHECK(text(card / "GAME/save1.bin") == "a newer save by the game");
        }
    }
    // a slot cut short anywhere, the first or another: made again whole, its old bytes beside the card; a slot of whole length stays,
    // whatever it holds. In one write, as the games make their data, and in two
    {
        constexpr size_t kWhole = 99264;
        const fs::path aside = card.string() + "-backup/GAME-cut";
        std::string noise(kWhole, 0);
        for (size_t i = 0; i < kWhole; ++i) noise[i] = static_cast<char>((i * 2654435761u) >> 24);
        const std::string good = "good" + std::string(kWhole - 8, 'g') + "save", fresh(kWhole, 'd');
        const auto make = [&](const char* n, bool two) {
            if (two) return put(n, 0x203, fresh);
            const int32_t f = open(n, 0x203);
            for (uint32_t i = 0; i < kWhole; ++i) ee_write<uint8_t>(kBuf + i, 'd');
            const int32_t r = (mc_write(f, kBuf, kWhole), result());
            mc_close(f), result();
            return f >= 0 && r == static_cast<int32_t>(kWhole);
        };
        mc_card_keep_saves(true);
        for (const size_t cut : {size_t{9}, size_t{5000}, size_t{50000}, size_t{99000}}) {
            for (const int slot : {0, 1}) {
                for (const bool two : {false, true}) {
                    fs::remove_all(card / "GAME");
                    fs::remove_all(aside);
                    fs::create_directories(card / "GAME");
                    const std::string was[3] = {slot == 0 ? good.substr(0, cut) : good, slot == 1 ? good.substr(0, cut) : good, noise};
                    for (int i = 0; i < 3; ++i) std::ofstream(card / "GAME" / ("save" + std::to_string(i) + ".bin"), std::ios::binary) << was[i];
                    mc_card_insert(card.string());
                    for (const char* n : {"/GAME/save0.bin", "/GAME/save1.bin", "/GAME/save2.bin"}) CHECK(make(n, two));
                    for (int i = 0; i < 3; ++i) CHECK(text(card / "GAME" / ("save" + std::to_string(i) + ".bin")) == (i == slot ? fresh : was[i]));
                    const std::string cut_file = "save" + std::to_string(slot) + ".bin";
                    CHECK(text(aside / cut_file) == good.substr(0, cut));
                    CHECK(std::distance(fs::directory_iterator(aside), fs::directory_iterator()) == 1);
                    // (again: another copy, the first one untouched)
                    std::ofstream(card / "GAME" / cut_file, std::ios::binary) << "cut a second time";
                    mc_card_insert(card.string());
                    CHECK(make(("/GAME/" + cut_file).c_str(), two) && text(card / "GAME" / cut_file) == fresh);
                    CHECK(text(aside / cut_file) == good.substr(0, cut) && text(aside / ("save" + std::to_string(slot) + "-2.bin")) == "cut a second time");
                }
            }
        }
        // (no room for the copy: the cut file stays, and the game hears that the write failed)
        fs::remove_all(aside);
        std::ofstream(aside) << "a file in the folder's place";
        std::ofstream(card / "GAME/save1.bin", std::ios::binary) << "cut again";
        mc_card_insert(card.string());
        CHECK(!make("/GAME/save1.bin", false) && text(card / "GAME/save1.bin") == "cut again");
        fs::remove_all(card.string() + "-backup");
        for (const char* n : {"save0.bin", "save1.bin", "save2.bin"}) std::ofstream(card / "GAME" / n) << "a good save, " << n;
    }
    mc_card_insert("");  // (in memory only: made again as on a PS2)
    CHECK((mc_mkdir(0, 0, name("/GAME")), result()) == 0 && put("/GAME/save1.bin", 0x203, "one save here") && put("/GAME/save1.bin", 0x203, "two save here"));
    CHECK(mc_card_get("GAME/save1.bin").at(0) == 't');
    mc_card_keep_saves(false);
    std::printf("memcard: %s\n", g_bad ? "FAILED" : "ok");
    return g_bad != 0;
}

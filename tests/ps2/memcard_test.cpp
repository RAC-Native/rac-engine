// The memory card's stand-in (rac/ps2/memcard.h) over a host directory, and a folder of another place shown on it: read by the game's
// calls, never written back there nor to the card's own directory, and none of the card's room taken (run.sh gives an empty folder).
#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/memcard.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
namespace RAC_PS2_NS {
std::string disc_boot_elf_path() { return "/nonexistent"; }
}  // namespace RAC_PS2_NS
namespace rac::platform {  // what memcard.cpp calls of the platform
fs::path data_dir() { return {}; }
std::FILE* open_file(const fs::path& p, const char* mode) { return std::fopen(p.c_str(), mode); }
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
    std::printf("memcard: %s\n", g_bad ? "FAILED" : "ok");
    return g_bad != 0;
}

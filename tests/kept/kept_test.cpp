// The settings kept with each saved game (rac/kept/kept.h): the file's form, and what is in force and what is general as saves are
// loaded, written and deleted and the player changes a setting. Everything is made in the folder given.
#include <rac/kept/kept.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

namespace fs = std::filesystem;
using namespace rac::kept;

static int g_bad = 0;
#define CHECK(x) ((x) ? void(0) : void((std::fprintf(stderr, "kept_test.cpp:%d: %s\n", __LINE__, #x), ++g_bad)))

constexpr uint16_t kFades = 4, kStyle = 0x41;
static Values values(uint8_t fades, const char* style) { return {{kFades, number(fades)}, {kStyle, text(style)}}; }

static void put(const fs::path& p, const std::vector<uint8_t>& d) {
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
}
static std::vector<uint8_t> get(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
// one frame of a host that holds its settings in `held`
static void frame(Kept& k, Values& held) {
    if (k.take(held)) k.settle(held);
}

static void form() {
    const Values v = values(1, "style modern");
    const std::vector<uint8_t> d = to_bytes(v, "R9PC");
    CHECK((std::vector<uint8_t>(d.begin(), d.begin() + 13) == std::vector<uint8_t>{'R', '9', 'P', 'C', 1, 0, 2, 0, 4, 0, 1, 0, 1}));
    Values back;
    CHECK(from_bytes(d, "R9PC", back) && back == v);
    CHECK(!from_bytes(d, "R8PC", back) && back.empty());  // another game's
    CHECK(!from_bytes({}, "R9PC", back) && !from_bytes({'R', '9', 'P', 'C', 1, 0, 0}, "R9PC", back));
    std::vector<uint8_t> later = d;
    later[4] = 2;
    CHECK(!from_bytes(later, "R9PC", back));
    // cut anywhere: what is whole before the cut, nothing read past the end
    for (size_t n = 8; n < d.size(); ++n) {
        const std::vector<uint8_t> cut(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(n));
        CHECK(from_bytes(cut, "R9PC", back) && back.size() == (n < 13 ? 0u : 1u));
    }
    std::vector<uint8_t> many = d;  // (a count and a size that lie)
    many[6] = many[7] = 0xff;
    CHECK(from_bytes(many, "R9PC", back) && back == v);
    many[10] = many[11] = 0xff;
    CHECK(from_bytes(many, "R9PC", back) && back.empty());
    CHECK(from_bytes(to_bytes({{1, std::vector<uint8_t>(0x10000)}, {2, number(3)}}, "R9PC"), "R9PC", back) && back == Values({{2, number(3)}}));
    CHECK(number_of(v, kFades, 2, 0) == 1 && number_of(v, kFades, 1, 0) == 0 && number_of(v, 9, 2, 7) == 7 && number_of(v, kStyle, 200, 5) == 5);
    CHECK(text_of(v, kStyle) == "style modern" && text_of(v, 9).empty());
}

int main(int, char** argv) {
    const fs::path data = argv[1], dir = data / "memcard" / "BASCUS-1RATCHET", save0 = dir / "save0.bin", save1 = dir / "save1.bin";
    fs::remove_all(data);
    fs::create_directories(dir);
    form();
    CHECK(beside(save0) == data / "BASCUS-1RATCHET-save0.pc");

    const Values general = values(0, "style third");
    Kept k("R9PC");
    Values held = general;
    k.start(general);
    CHECK(!k.take(held));

    // a save written with the player's changes; the save's folder has nothing of ours in it
    held = values(1, "style modern");
    k.choose(held);
    CHECK(k.general() == held);
    CHECK(k.written(save0));
    CHECK(fs::exists(beside(save0)) && fs::is_empty(dir));

    // another one with others; then the first loaded: its own back, the general ones as they were
    held = values(0, "style lock");
    k.choose(held);
    CHECK(k.written(save1));
    k.loaded(save0);
    CHECK(k.take(held) && held == values(1, "style modern"));
    k.settle(held);
    CHECK(!k.take(held));
    k.choose(held);  // (every frame: nothing changed by the player)
    CHECK(k.general() == values(0, "style lock"));

    // a save without a file: the general settings, not the last save's
    k.loaded(dir / "save2.bin");
    frame(k, held);
    CHECK(held == values(0, "style lock"));

    // a change while a save is loaded: general too, that setting alone
    k.loaded(save0);
    frame(k, held);
    held[kFades] = number(0);
    k.choose(held);
    CHECK(k.general() == values(0, "style lock"));
    CHECK(k.written(save0));
    k.loaded(save1);
    k.loaded(save0);
    frame(k, held);
    CHECK(held == values(0, "style modern"));

    // a save loaded between the host's take and its choose (the other thread): not undone, not taken for a choice
    k.loaded(save1);
    frame(k, held);
    k.loaded(save0);
    k.choose(held);
    CHECK(k.general() == values(0, "style lock"));
    frame(k, held);
    CHECK(held == values(0, "style modern"));

    // written before the host took the load: the loaded ones
    k.loaded(save1);
    CHECK(k.written(dir / "save3.bin") && get(beside(dir / "save3.bin")) == get(beside(save1)));

    // a new game
    k.loaded(save0);
    k.fresh();
    frame(k, held);
    CHECK(held == k.general());

    // a value the host cannot use, a text it reads in part, an id it does not have: no choice of the player's
    put(beside(save1), to_bytes({{kFades, number(9)}, {kStyle, text("style modern new 1")}, {77, number(1)}}, "R9PC"));
    k.loaded(save1);
    CHECK(k.take(held) && held.size() == 2);
    held = values(0, "style modern");
    k.settle(held);
    k.choose(held);
    CHECK(k.general() == values(0, "style lock"));
    CHECK(k.written(save1));
    Values in;
    CHECK(from_bytes(get(beside(save1)), "R9PC", in) && in == held);

    // damaged: as without one
    put(beside(save1), {'R', '9', 'P', 'C', 1});
    k.loaded(save1);
    frame(k, held);
    CHECK(held == k.general());

    // deleted, twice
    k.deleted(save0);
    k.deleted(save0);
    CHECK(!fs::exists(beside(save0)) && fs::exists(beside(save1)));

    // a file that cannot be written: said, and nothing of the save it replaced stays (a folder in its temporary file's place)
    CHECK(k.written(save0));
    fs::create_directories(fs::path(beside(save0)) += ".tmp");
    if (!k.written(save0)) CHECK(!fs::exists(beside(save0)));
    else CHECK(false);

    // both threads at once (for the thread sanitizer)
    std::thread game([&] {
        for (int i = 0; i < 200; ++i) k.loaded(i % 2 != 0 ? save1 : save0), k.written(dir / "save4.bin");
    });
    for (int i = 0; i < 2000; ++i) {
        frame(k, held);
        k.choose(held);
    }
    game.join();
    CHECK(k.general() == values(0, "style lock"));

    std::printf("kept: %s\n", g_bad == 0 ? "ok" : "FAILED");
    return g_bad != 0;
}

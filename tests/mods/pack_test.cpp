#include <rac/mods/library.h>
#include <rac/texture_packs/gs.h>

#include <cstdio>
#include <cstring>

#define CHECK(test)                                                                                                                             \
    do {                                                                                                                                        \
        if (!(test)) {                                                                                                                          \
            std::fprintf(stderr, "failed line %d\n", __LINE__);                                                                                 \
            return 1;                                                                                                                           \
        }                                                                                                                                       \
    } while (false)

int main() {
    using namespace rac::packs;
    CHECK(!enabled());
    CHECK(normalize("01-A-00005E13") == "1-a-00001e13");
    CHECK(normalize("F-0A-R17x17-00001E13") == "f-a-r17x17-00001e13");
    CHECK(normalize("F-r0017000600210008-00001e13") == "f-r25x17-00001e13");
    CHECK(normalize("F-r00x-00001e13").empty());
    CHECK(normalize("1-00000000-mip1").empty());
    Image img;
    Bytes data(128 + 16);
    std::memcpy(data.data(), "DDS ", 4);
    data[4] = 124;
    data[12] = data[16] = 4;
    data[28] = 2;
    data[76] = 32;
    data[80] = 4;
    std::memcpy(data.data() + 84, "DXT1", 4);
    data[129] = 0xf8;
    data[136] = 0x1f;
    CHECK(decode(data, img));
    CHECK(img.w == 4 && img.h == 4 && img.mips.size() == 3);
    CHECK(img.mips[0][0] == 0xff0000ff && img.mips[2][0] == 0xffff0000);
    data.pop_back();
    CHECK(!decode(data, img));
    data[17] = 255;
    CHECK(!decode(data, img));
    CHECK(!decode({}, img));
    rac::mods::Config config;
    config.mods = "mods";
    config.choices = "mods.txt";
    config.game = "rac1";
    rac::mods::Library library;
    library.find(config);
    CHECK(library.list().size() == 3 && !library.any_active());
    for (size_t i = 0; i < 3; ++i) {
        CHECK(!library.list()[i].code && !library.list()[i].texture_pack.empty());
        library.set_enabled(i, true);
    }
    CHECK(library.restart_pending() && !library.any_active());
    library.find(config);
    CHECK(library.active_count() == 3);
    std::vector<Pack> packs;
    for (const auto& m : library.list()) packs.push_back({m.folder, m.name, m.texture_pack});
    start(packs);
    CHECK(enabled());
    std::array<std::uint32_t, 256> palette{};
    std::array<Bytes, 2> rows = {Bytes(1024), Bytes(256)};
    for (size_t i = 0; i < 1024; ++i) rows[0][i] = std::uint8_t(i);
    auto base = find(32, 32, palette, rows, 1);
    auto chain = find(32, 32, palette, rows);
    CHECK(base && base->mips.front()[0] == 0x80332211);
    CHECK(chain && chain->mips.front()[0] == 0x80665544);
    std::uint32_t dst = 0;
    copy(*chain, 0, 1, 1, &dst, true);
    CHECK(dst == 0xff665544);
    rows[0].resize(64);
    CHECK(!find(8, 8, palette, rows, 1));
    CHECK(find(8, 8, palette, rows, 1, 27));
    size_t budget = 5;
    CHECK(!fit(base, budget) && budget == 5);
    budget = 6;
    CHECK(fit(base, budget) && budget == 0);
    rows[0].resize(1024);
    for (size_t i = 0; i < 1024; ++i) rows[0][i] = std::uint8_t(i);
    // A clamped draw into the middle of a sheet. The original and all pixels
    // outside the rectangle stay available to other draws and host UI checks.
    struct Texture {
        unsigned w = 64, h = 64;
        std::uint64_t id = 5;
        std::shared_ptr<const Source> pack_source;
        std::vector<std::uint32_t> px = std::vector<std::uint32_t>(64 * 64, 42), replacement;
    };
    struct Draw {
        struct {
            std::uint64_t clamp = 10ull | (5ull << 4) | (36ull << 14) | (9ull << 24) | (40ull << 34);
        } st;
        int mip_n = 0;
        std::shared_ptr<const Texture> tex, mip_tex[3];
    } primitive;
    auto sheet = std::make_shared<Texture>();
    sheet->pack_source = std::make_shared<Source>(Source{palette, Bytes(64 * 64)});
    primitive.tex = sheet;
    draw(primitive);
    CHECK(primitive.tex != sheet && primitive.tex->px == sheet->px && sheet->replacement.empty());
    CHECK(primitive.tex->replacement[9 * 64 + 4] == 42 && primitive.tex->replacement[9 * 64 + 5] == 0x80332211);
    CHECK(primitive.tex->replacement[40 * 64 + 36] == 0x80332211 && primitive.tex->replacement[40 * 64 + 37] == 42);
    primitive.tex = sheet;
    primitive.st.clamp += (64ull << 34);
    draw(primitive);
    CHECK(primitive.tex == sheet);
    palette.back() = 1;
    CHECK(!find(32, 32, palette, rows));
}

// tests/skin/skin_test.cpp: rac::skin on made-up skins and textures (docs/skins.md). Images on disk here are "W H\n" and
// the RGBA words, the test's own format: the game's PNG reader is the game's.
#include <rac/skin/skin.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <algorithm>
#include <set>
#include <string>

namespace fs = std::filesystem;
using namespace rac::skin;

static int g_failed = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            ++g_failed;                                                       \
        }                                                                     \
    } while (0)

static Image noise(std::uint32_t w, std::uint32_t h, std::uint64_t seed) {
    Image img{w, h, std::vector<std::uint32_t>(w * h)};
    for (auto& px : img.rgba) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        px = static_cast<std::uint32_t>(seed >> 32);
    }
    return img;
}
static void write_image(const fs::path& p, const Image& img) {
    std::ofstream f(p, std::ios::binary);
    f << img.w << ' ' << img.h << '\n';
    f.write(reinterpret_cast<const char*>(img.rgba.data()), static_cast<std::streamsize>(img.rgba.size() * 4));
}
static bool load_image(const fs::path& p, Image& out, std::string& error) {
    std::ifstream f(p, std::ios::binary);
    if (!f || !(f >> out.w >> out.h) || f.get() != '\n') return error = p.string() + ": not an image", false;
    out.rgba.resize(out.w * out.h);
    f.read(reinterpret_cast<char*>(out.rgba.data()), static_cast<std::streamsize>(out.rgba.size() * 4));
    return f ? true : (error = p.string() + ": short", false);
}
static void write_text(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

static void test_eyes(const fs::path& root) {
    Skin s;
    std::string error;
    CHECK(parse_skin(R"({"eyes":"#3aA0fF"})", s, error) && s.eyes == 0x3aa0ff && s.textures.empty());
    CHECK(parse_skin(R"({"eyes":"#000000","textures":{}})", s, error) && s.eyes == 0);
    CHECK(parse_skin(R"({"textures":{}})", s, error) && !s.eyes);
    CHECK(!parse_skin(R"({"eyes":"blue"})", s, error));
    CHECK(!parse_skin(R"({"eyes":"#abcdef","textures":[]})", s, error));

    const auto dir = root / "skins/robot";
    fs::create_directories(dir);
    Catalog cat("rac1", load_image);
    const std::vector<fs::path> roots{root};
    for (const std::string value : {R"("#abc")", R"("#11223344")", R"("123456")", R"("#abcdefg")", R"("#xx0022")",
                                    R"("blue")", "42", "4294967295", "false", "null", "[]", "{}"}) {
        write_text(dir / "skin.json", R"({"name":"Steel","character":"clank","eyes":)" + value +
                   R"(,"textures":{"00000000000000aa":{"recolour":[{"hue":90}]}}})");
        std::vector<std::string> log;
        cat.scan(roots, log);
        const auto* skin = cat.find("robot");
        CHECK(skin && !skin->eyes && skin->textures.size() == 1);
        CHECK(log.size() == 1 && log[0].starts_with("[skins] robot (Steel)") && log[0].find("invalid eyes " + value) != std::string::npos);
    }
    write_text(dir / "skin.json", R"({"character":"clank","eyes":"#ffffff"})");
    std::vector<std::string> log;
    cat.scan(roots, log);
    const auto* first = cat.find("robot");
    write_text(dir / "skin.json", R"({"character":"clank","eyes":"#ff00ff"})");
    cat.scan(roots, log);
    CHECK(first && cat.find("robot") && first->stamp != cat.find("robot")->stamp);
}

static void test_parse() {
    Skin s;
    std::string e;
    CHECK(parse_skin(R"({"name":"P3","author":"a","character":"hero","game":["rac1","rac3"],"slot_default":3,
        "textures":{"00112233445566aa":"body.png",
                    "ffeeddccbbaa9988":{"mask":"m.png","recolour":[{"region":1,"hue":20,"sat":1.2},{"colour":"FF8800","value":0.5}],"overlay":"o.png"}}})",
                     s, e));
    CHECK(s.name == "P3" && s.slot_default == 3 && s.games.size() == 2 && s.for_game("rac3") && !s.for_game("rac2"));
    CHECK(s.textures.size() == 2 && s.textures[0].texture == 0x00112233445566aaull && s.textures[0].png == "body.png");
    CHECK(s.textures[1].recolour.size() == 2 && s.textures[1].recolour[0].region == 1 && s.textures[1].recolour[1].colour == 0xff8800u);
    CHECK(s.textures[1].recolour[1].region == -1);
    const char* bad[] = {
        "", "[]", R"({"name":"x"})", R"({"textures":{"123":"a.png"}})", R"({"textures":{"00112233445566aa":"../x.png"}})",
        R"({"textures":{"00112233445566aa":{}}})", R"({"textures":{"00112233445566aa":{"png":"a","diff":"b"}}})",
        R"({"textures":{"00112233445566aa":{"recolour":[{"colour":"red"}]}}})", R"({"textures":{"00112233445566aa":"a.png"}} x)",
    };
    for (const char* b : bad) {
        Skin k;
        std::string err;
        CHECK(!parse_skin(b, k, err) && !err.empty());
    }
    // a matrix: 12 numbers in range, alone in its entry
    const auto matrix = [](const std::string& m, const std::string& beside = "") {
        Skin k;
        std::string err;
        const bool ok = parse_skin(R"({"textures":{"00112233445566aa":{"recolour":[{"matrix":)" + m + beside + "}]}}}", k, err);
        CHECK(ok ? k.textures[0].recolour[0].matrix.has_value() : !err.empty());
        return ok;
    };
    CHECK(matrix("[1,0,0,0, 0,1,0,0, 0,0,1,0]") && matrix("[-16,16,0,0, 0,1,0,0, 0,0,1,0.5]"));
    CHECK(!matrix("[1,0,0,0, 0,1,0,0, 0,0,1]") && !matrix("[1,0,0,0, 0,1,0,0, 0,0,1,0,0]") && !matrix("1") && !matrix("[]"));
    CHECK(!matrix("[1,0,0,0, 0,1,0,0, 0,0,1,16.5]") && !matrix("[1e999,0,0,0, 0,1,0,0, 0,0,1,0]") && !matrix("[-1e30,0,0,0, 0,1,0,0, 0,0,1,0]"));
    CHECK(!matrix("[nan,0,0,0, 0,1,0,0, 0,0,1,0]") && !matrix(R"(["1",0,0,0, 0,1,0,0, 0,0,1,0])"));
    CHECK(!matrix("[1,0,0,0, 0,1,0,0, 0,0,1,0]", R"(,"sat":0.5)") && matrix("[1,0,0,0, 0,1,0,0, 0,0,1,0]", R"(,"region":2)"));
    Skin any;
    CHECK(parse_skin(R"({"game":"*","textures":{"00112233445566aa":"a.png"}})", any, e) && any.for_game("dl"));
}

// skin.json is a file anybody writes: escapes, numbers no colour has, cut short or altered anywhere
static void test_json() {
    const auto name = [](const std::string& text, std::string& out) {
        Skin k;
        std::string err;
        const bool ok = parse_skin(R"({"name":")" + text + R"(","textures":{"00112233445566aa":"a.png"}})", k, err);
        CHECK(ok || !err.empty());
        out = k.name;
        return ok;
    };
    std::string n;
    CHECK(name(R"(a\"b\\c\/d\n\t\r\b\f)", n) && n == "a\"b\\c/d\n\t\r\b\f");
    CHECK(name(R"(\u0041\u00e8\u20AC\ud83d\ude00!)", n) && n == "A\xc3\xa8\xe2\x82\xac\xf0\x9f\x98\x80!");
    CHECK(name("\xc3\xa8", n) && n == "\xc3\xa8");  // (as it is)
    for (const char* bad : {R"(\x)", R"(\u12)", R"(\u12g4)", R"(\ud83d)", R"(\ud83dx)", R"(\ud83d\u0041)", R"(\ude00)", "a\nb", "\\"}) CHECK(!name(bad, n));

    const Image orig = noise(4, 4, 11);
    // what parses can be applied: no number of a recolour gives a colour that is none
    for (const char* number : {"0", "-0", "360", "-360", "719.999", "-1e-30", "1e8", "-1e8", "1e9", "1e10", "1e38", "1e39", "-1e39", "1e308", "1e999", "-1e999"})
        for (const char* what : {"hue", "sat", "value", "region"}) {
            Skin k;
            std::string err;
            Image out;
            if (!parse_skin(std::string(R"({"slot_default":)") + number + R"(,"textures":{"00112233445566aa":{"recolour":[{")" + what + "\":" + number + "}]}}}", k, err)) {
                CHECK(!err.empty() && std::fabs(std::strtod(number, nullptr)) > 1e9);
                continue;
            }
            CHECK(std::fabs(std::strtod(number, nullptr)) <= 1e9 && apply(k.textures[0], &orig, {}, out, err) && out.rgba.size() == 16);
            for (std::size_t i = 0; i < out.rgba.size(); ++i) CHECK(out.rgba[i] >> 24 == orig.rgba[i] >> 24);
        }

    const std::string whole = R"({"name":"\u00e8","author":null,"game":["rac1","*"],"slot_default":2,"other":[true,false,{"a":[]}],"textures":{)"
                              R"("00112233445566aa":{"scale":2,"filter":"bilinear","mask":"m","diff":"d","recolour":[{"region":1,"hue":20.5,"sat":1.2},)"
                              R"({"region":2,"matrix":[1,0,0,0,0,1,0,0,0,0,1,0.5]},{"colour":"FF8800"}],"overlay":[{"file":"a","blend":"add","opacity":0.5,"region":1}]}}})";
    Skin s;
    std::string e;
    CHECK(parse_skin(whole, s, e) && s.name == "\xc3\xa8" && s.slot_default == 2);
    for (std::size_t i = 0; i < whole.size(); ++i) {
        Skin k;
        CHECK(!parse_skin(std::string_view(whole).substr(0, i), k, e));  // (cut: never a skin)
    }
    CHECK(!parse_skin(std::string(100000, '['), s, e) && !parse_skin(R"({"a":)" + std::string(100000, '{'), s, e));
    RecipeImages files;
    files.mask = noise(8, 8, 12), files.diff = noise(8, 8, 13), files.layers = {noise(8, 8, 14)};
    for (auto& px : files.mask.rgba) px &= 3;
    std::uint64_t seed = 15;
    int kept = 0;
    for (int round = 0; round < 20000; ++round) {
        std::string t = whole;
        for (int c = 0; c < 1 + round % 3; ++c) {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            const std::size_t at = (seed >> 33) % t.size();
            const char* put = "0123456789eE+-.,:\"\\[]{}u\0x";
            if (round & 1) t[at] = put[(seed >> 20) % 26];
            else t.erase(at, 1 + (seed >> 20) % 4);
        }
        Skin k;
        if (!parse_skin(t, k, e)) continue;
        for (const TextureRecipe& r : k.textures) {
            Image out;
            kept += apply(r, &orig, files, out, e);
        }
    }
    CHECK(kept > 100);
}

static void test_recipes() {
    const Image orig = noise(37, 19, 1), painted = noise(37, 19, 2);
    Image diff, out;
    std::string e;
    CHECK(make_diff(orig, painted, diff, e));
    TextureRecipe r;
    r.diff = "d";
    RecipeImages files;
    files.diff = diff;
    CHECK(apply(r, &orig, files, out, e) && out == painted);  // the round trip is exact
    CHECK(!apply(r, nullptr, files, out, e));                // a recipe needs the original
    Image small;
    CHECK(!make_diff(orig, noise(8, 8, 3), small, e));
    files.diff = noise(8, 8, 3);
    CHECK(!apply(r, &orig, files, out, e));

    // a painter's texture at twice the size: the original repeated 2 x 2, then the diff
    {
        const Image big = noise(74, 38, 4), up = upscale(orig, 2);
        CHECK(up.w == 74 && up.h == 38 && up.rgba[0] == orig.rgba[0] && up.rgba[1] == orig.rgba[0] && up.rgba[74] == orig.rgba[0] &&
              up.rgba[2] == orig.rgba[1]);
        Image d2;
        CHECK(make_diff(up, big, d2, e));
        TextureRecipe rs;
        rs.diff = "d";
        rs.scale = 2;
        RecipeImages fs;
        fs.diff = d2;
        CHECK(apply(rs, &orig, fs, out, e) && out == big);
        Skin k;
        CHECK(parse_skin(R"({"textures":{"00112233445566aa":{"diff":"d.png","scale":2}}})", k, e) && k.textures[0].scale == 2);
        CHECK(!parse_skin(R"({"textures":{"00112233445566aa":{"diff":"d.png","scale":3.5}}})", k, e));
        CHECK(!parse_skin(R"({"textures":{"00112233445566aa":{"diff":"d.png","scale":9}}})", k, e));
    }

    // recolour by mask: region 1 changed, region 0 left alone, alpha kept
    Image grey{2, 1, {0x80404040u, 0x80404040u}};
    TextureRecipe rc;
    rc.mask = "m";
    rc.recolour.push_back({.region = 1, .colour = 0x0000ff});
    RecipeImages mf;
    mf.mask = Image{2, 1, {0, 1}};
    CHECK(apply(rc, &grey, mf, out, e));
    CHECK(out.rgba[0] == 0x80404040u);
    // grey has no hue: taking blue's hue and saturation at grey's value 0x40 gives (0, 0, 0x40)
    CHECK(out.rgba[1] == 0x80400000u);
    // hue +120 on red -> green; value 0.5
    Image red{1, 1, {0xff0000ffu}};
    TextureRecipe rh;
    rh.recolour.push_back({.hue = 120, .value = 0.5f, .colour = std::nullopt});
    CHECK(apply(rh, &red, {}, out, e) && out.rgba[0] == 0xff008000u);

    // a matrix: red and blue exchanged with a constant, clamped at both ends, by region; the alpha kept
    TextureRecipe rm;
    rm.mask = "m";
    rm.recolour.push_back({.region = 1, .colour = std::nullopt, .matrix = std::array<float, 12>{0, 0, 1, 0.2f, 0, -1, 0, 0, 2, 0, 0, 0}});
    Image two{2, 1, {0x80336699u, 0x80336699u}};
    CHECK(apply(rm, &two, mf, out, e) && out.rgba[0] == 0x80336699u && out.rgba[1] == 0x80ff0066u);

    // overlay: half-transparent white over black
    Image black{1, 1, {0xff000000u}};
    TextureRecipe ro;
    ro.overlay = "o";
    RecipeImages of;
    of.overlay = Image{1, 1, {0x80ffffffu}};
    CHECK(apply(ro, &black, of, out, e) && out.rgba[0] == 0xff808080u);

    // a whole picture needs no original
    TextureRecipe rp;
    rp.png = "p";
    RecipeImages pf;
    pf.png = painted;
    CHECK(apply(rp, nullptr, pf, out, e) && out == painted);
}

static void test_assign() {
    const std::vector<Offer> four = {{"a", 1}, {"b", 2}, {"c", 3}, {"d", 4}};
    // single player: unchosen wears the original
    std::vector<std::string> sp = {""};
    CHECK(assign(sp, four, false, 1) == std::vector<std::string>{"original"});
    // multiplayer, nobody chose: each their own slot's
    std::vector<std::string> none(4);
    CHECK(assign(none, four, true, 1) == (std::vector<std::string>{"a", "b", "c", "d"}));
    // player 1 chose "b": player 2's own is taken, so player 2 gets the one left free
    std::vector<std::string> one = {"b", "", "", ""};
    auto w = assign(one, four, true, 7);
    CHECK(w[0] == "b" && w[2] == "c" && w[3] == "d" && w[1] == "a");
    // three skins for players 2..4 and the original offered for player 1: player 1 never takes player 2's
    const std::vector<Offer> anya = {{"original", 1}, {"p2", 2}, {"p3", 3}, {"p4", 4}};
    for (std::uint64_t seed = 0; seed < 20; ++seed)
        CHECK(assign(none, anya, true, seed) == (std::vector<std::string>{"original", "p2", "p3", "p4"}));
    const std::vector<Offer> three = {{"p2", 2}, {"p3", 3}, {"p4", 4}};
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
        w = assign(none, three, true, seed);
        CHECK(w[1] == "p2" && w[2] == "p3" && w[3] == "p4" && !w[0].empty());
    }
    // two chose the same: allowed
    std::vector<std::string> same = {"c", "c"};
    CHECK(assign(same, four, true, 1) == (std::vector<std::string>{"c", "c"}));
    // an unknown id is as not chosen; kOriginal is a choice
    std::vector<std::string> odd = {"zzz", "original"};
    w = assign(odd, four, true, 1);
    CHECK(w[0] == "a" && w[1] == "original");
    // no slots: random among the free, the same for the same seed, all different while some are free
    const std::vector<Offer> plain = {{"a", 0}, {"b", 0}, {"c", 0}, {"d", 0}};
    auto w1 = assign(none, plain, true, 42), w2 = assign(none, plain, true, 42);
    CHECK(w1 == w2);
    std::set<std::string> distinct(w1.begin(), w1.end());
    CHECK(distinct.size() == 4);
    // more players than skins: still one each
    std::vector<std::string> six(6);
    w = assign(six, plain, true, 3);
    CHECK(w.size() == 6 && std::none_of(w.begin(), w.end(), [](const std::string& s) { return s.empty() || s == "original"; }));
    // no skins: the original
    CHECK(assign(none, {}, true, 1) == std::vector<std::string>(4, "original"));
}

static void test_catalog(const fs::path& scratch) {
    fs::remove_all(scratch);
    const fs::path hi = scratch / "mod_hi", lo = scratch / "mod_lo";
    for (const char* id : {"p2", "p3", "other", "broken", "missing", "original"}) fs::create_directories(lo / "skins" / id);
    fs::create_directories(hi / "skins" / "p3");
    const Image orig = noise(16, 16, 9), painted = noise(16, 16, 10);
    Image diff;
    std::string e;
    CHECK(make_diff(orig, painted, diff, e));
    write_image(lo / "skins/p2/d.img", diff);
    write_text(lo / "skins/p2/skin.json", R"({"name":"Two","slot_default":2,"game":"rac1","textures":{"00000000000000aa":{"diff":"d.img"}}})");
    write_text(lo / "skins/p3/skin.json", R"({"name":"Three low","textures":{"00000000000000aa":{"recolour":[{"hue":90}]}}})");
    write_text(hi / "skins/p3/skin.json", R"({"name":"Three high","textures":{"00000000000000aa":{"recolour":[{"hue":180}]}}})");
    write_text(lo / "skins/other/skin.json", R"({"game":"rac3","textures":{"00000000000000aa":"x.img"}})");
    write_text(lo / "skins/broken/skin.json", R"({"textures":)");
    write_text(lo / "skins/missing/skin.json", R"({"textures":{"00000000000000aa":"nothere.img"}})");
    write_text(lo / "skins/original/skin.json", R"({"textures":{"00000000000000aa":{"recolour":[{"hue":1}]}}})");

    Catalog cat("rac1", load_image);
    std::vector<std::string> log;
    const std::vector<fs::path> roots = {hi, lo};
    cat.scan(roots, log);
    for (const auto& l : log) std::printf("%s\n", l.c_str());
    CHECK(cat.skins().size() == 2);
    CHECK(cat.find("p3") && cat.find("p3")->name == "Three high");  // the first root wins
    CHECK(cat.find("other") == nullptr && cat.find("broken") == nullptr && cat.find("missing") == nullptr);
    CHECK(cat.find("p2") && cat.find("p2")->stamp != 0);
    const auto offers = cat.offers("hero");
    CHECK(offers.size() == 2);

    auto t = cat.texture(*cat.find("p2"), 0xaa, &orig);
    CHECK(t && *t == painted);
    CHECK(cat.texture(*cat.find("p2"), 0xaa, &orig) == t);  // made once
    CHECK(cat.texture(*cat.find("p2"), 0xbb, &orig) == nullptr);  // not its texture
    // a recipe without the original fails once, logged, and the texture is left alone
    cat.forget_textures();
    CHECK(cat.texture(*cat.find("p3"), 0xaa, nullptr) == nullptr);
    const auto tl = cat.take_log();
    CHECK(tl.size() == 1);

    const auto folder = hi / "skins/p3";
    write_text(folder / "skin.json", R"({"textures":{"00000000000000aa":{"overlay":[{"file":"a.img"},{"file":"b.img"}]}}})");
    write_image(folder / "a.img", orig);
    write_image(folder / "b.img", Image{1,1,{0xff0000ff}});
    Catalog layered("rac1", load_image);
    layered.scan(roots, log);
    auto first = layered.find("p3");
    CHECK(first && !layered.texture(*first, 0xaa, &orig)); // mismatched size
    Image solid{16,16,std::vector<std::uint32_t>(256, 0xff0000ff)};
    write_image(folder / "b.img", solid);
    Catalog changed("rac1", load_image);
    changed.scan(roots, log);
    auto second = changed.find("p3");
    CHECK(first && second && first->stamp != second->stamp);
    auto made = changed.texture(*second, 0xaa, &orig);
    for (std::size_t i = 0; i < solid.rgba.size(); ++i) solid.rgba[i] = (orig.rgba[i] & 0xff000000u) | 255;
    CHECK(made && *made == solid);

    // the stamp follows the files
    const std::uint64_t before = cat.find("p2")->stamp;
    diff.rgba[0] ^= 1;
    write_image(lo / "skins/p2/d.img", diff);
    Catalog again("rac1", load_image);
    again.scan(roots, log);
    CHECK(again.find("p2") && again.find("p2")->stamp != before);
}

static void test_layers() {
    Skin skin;
    std::string err;
    auto parse = [&](std::string body) {
        return parse_skin(R"({"textures":{"00000000000000aa":{)" + body + "}}}", skin, err);
    };
    CHECK(!parse(R"("overlay":[{"file":"../x"}])"));
    CHECK(!parse(R"("overlay":[{"file":"x","region":1}])"));
    CHECK(!parse(R"("overlay":[{"file":"x","opacity":1.1}])"));
    CHECK(!parse(R"("overlay":[{"file":"x","blend":"wat"}])"));
    CHECK(!parse(R"("filter":"linear","overlay":"x")"));
    CHECK(parse(R"("scale":2,"filter":"bilinear","mask":"m","overlay":[{"file":"a","opacity":0.5,"region":1},{"file":"b","blend":"add"}])"));
    if (skin.textures.empty()) return;
    auto r = skin.textures.front();
    Image src{2, 1, {0xff000000, 0xffffffff}}, out;
    RecipeImages f;
    CHECK(!apply(r, &src, f, out, err));
    f.layers = {{4, 2, std::vector<std::uint32_t>(8, 0xff0000ff)}, {4, 2, std::vector<std::uint32_t>(8, 0xff000010)}};
    CHECK(!apply(r, &src, f, out, err));
    f.mask = {4, 2, {1,0,0,0,1,0,0,0}};
    CHECK(apply(r, &src, f, out, err));
    CHECK((out.rgba == std::vector<std::uint32_t>{0xff000090,0xff404050,0xffbfbfcf,0xffffffff,
                                                 0xff000090,0xff404050,0xffbfbfcf,0xffffffff}));
    r.layers.clear();
    src.rgba = {0xff0000ff, 0x0000ff00};
    CHECK(apply(r, &src, {}, out, err));
    CHECK(out.rgba[1] == 0xbf0000ff && out.rgba[2] == 0x400000ff);
    src = {1, 1, {0x7fc04040}};
    f.layers = {{1,1,{0xff808080}}};
    for (auto [mode, expected] : {std::pair{Blend::Normal, 0x7f808080u}, {Blend::Multiply, 0x7f602020u},
                                 {Blend::Screen, 0x7fe0a0a0u}, {Blend::Overlay, 0x7fc04040u}, {Blend::Add, 0x7fffc0c0u}}) {
        TextureRecipe single;
        single.layers.push_back({"x", mode});
        CHECK(apply(single, &src, f, out, err));
        CHECK(out.rgba[0] == expected);
    }
}

int main(int argc, char** argv) {
    const fs::path scratch = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "rac_skin_test";
    test_parse();
    test_eyes(scratch / "eyes");
    test_json();
    test_layers();
    test_recipes();
    test_assign();
    test_catalog(scratch);
    if (g_failed) {
        std::fprintf(stderr, "%d checks failed\n", g_failed);
        return 1;
    }
    std::printf("skin: all checks passed\n");
    return 0;
}

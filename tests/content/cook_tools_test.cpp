// tests/content: rac::content's ToolCooker (cook_tools.h; docs/modding.md, section 4 "L2"): the engine's converters run as
// cookers on a mod made here, their builds recorded and checked.
//   cook_tools_test <scratch dir> <the engine's tools dir>
#include <rac/content/cook_tools.h>
#include <rac/platform/platform.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace rac::content;

static int g_fail = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                         \
        }                                                                     \
    } while (0)

static void put(const fs::path& p, const std::string& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}

static std::string get(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

static void u32(std::string& s, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: cook_tools_test <scratch dir> <tools dir>\n");
        return 2;
    }
    const fs::path root = argv[1], tools = argv[2];
    fs::remove_all(root);
    const fs::path mod = root / "mod", build = root / "build";

    // an MRPT of two textures (8 x 4 with two mips; 4 x 4 with one), exported into the mod by textures.py
    std::string mrpt;
    u32(mrpt, 0x5450524d);
    u32(mrpt, 1);
    u32(mrpt, 2);
    for (int t = 0; t < 2; ++t) {
        const int w = t == 0 ? 8 : 4, h = 4;
        u32(mrpt, 10 + t);
        u32(mrpt, w);
        u32(mrpt, h);
        for (int i = 0; i < 1024; ++i) mrpt.push_back(static_cast<char>((i % 4 == 3) ? (i * 7) % 0x81 : (i * 13 + t) & 0xff));
        const int mips = t == 0 ? 2 : 1;
        u32(mrpt, mips);
        for (int m = 0; m < mips; ++m) {
            const int n = (w >> m) * (h >> m);
            u32(mrpt, n);
            for (int i = 0; i < n; ++i) mrpt.push_back(static_cast<char>((i * 5 + m) % 32));
        }
    }
    put(root / "src.mrpt", mrpt);
    const std::string py = rac::platform::python_program();
    if (rac::platform::run_quiet({py, "-c", "pass"}) != 0) return std::printf("cook_tools: no Python here\n"), 77;
    CHECK(rac::platform::run_quiet({py, (tools / "cook" / "textures.py").string(), "export", (root / "src.mrpt").string(),
                                    (mod / "textures" / "wall").string()}) == 0);
    // a glTF of one triangle (its buffer a data URI), y up
    put(mod / "models" / "tri.gltf",
        R"({"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": "tri"}],
 "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
 "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
 "bufferViews": [{"buffer": 0, "byteLength": 36}],
 "buffers": [{"byteLength": 36, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})");

    ToolCooker tex("textures", tools), mdl("models", tools);
    CHECK(tool_steps() == (std::vector<std::string>{"textures", "models"}));
    CHECK(tex.check(mod, build).find("needs setup (no build in") == 0);
    CookRequest req{mod, build, root / "data"};
    const CookResult a = tex.cook(req), b = mdl.cook(req);
    std::printf("%s%s", a.log.c_str(), b.log.c_str());
    CHECK(a.ok && b.ok);
    CHECK(get(build / "textures" / "wall.mrpt") == mrpt);  // the mod's PNGs, unchanged, give the original file back
    const std::string obj = get(build / "models" / "tri.obj");
    CHECK(obj.find("v 0.0 0.0 0.0") != std::string::npos && obj.find("v 1.0 0.0 0.0") != std::string::npos &&
          obj.find("v 0.0 0.0 1.0") != std::string::npos && obj.find("f 1 2 3") != std::string::npos);  // (y up -> z up)
    CHECK(tex.check(mod, build).empty() && mdl.check(mod, build).empty());
    CHECK(get(build / "textures.json").find("{\"cooker\": \"textures\", \"version\": 1, \"inputs\": \"") == 0);

    // a source changed: that step's build is old, the other's is not; cooked again, usable again
    put(mod / "models" / "extra.txt", "a note");
    CHECK(mdl.check(mod, build) == "needs setup (the mod's files changed since its build)");
    CHECK(tex.check(mod, build).empty());
    CHECK(mdl.cook(req).ok && mdl.check(mod, build).empty());
    // a damaged record; another version's record
    put(build / "textures.json", "{\"cooker\": \"textures\"}\n");
    CHECK(tex.check(mod, build) == "needs setup (its textures.json is damaged)");
    put(build / "textures.json", "{\"cooker\": \"textures\", \"version\": 99, \"inputs\": \"0000000000000000\"}\n");
    CHECK(tex.check(mod, build) == "needs setup (built by another version)");
    // a source the converter refuses: the step fails, leaves no record, its log names the file
    put(mod / "models" / "bad.gltf", "{ not json");
    const CookResult c = mdl.cook(req);
    CHECK(!c.ok && c.log.find("models/bad.gltf: not cooked") != std::string::npos);
    CHECK(!fs::exists(build / "models.json"));
    CHECK(mdl.check(mod, build).find("needs setup (no build in") == 0);
    // a tools folder that is not there: the step fails, says so
    ToolCooker lost("textures", root / "no-tools");
    const CookResult d = lost.cook(CookRequest{mod, root / "build2", root / "data"});
    CHECK(!d.ok && d.log.find("could not run tools/cook/rac_cook.py") != std::string::npos);

    // a step whose inputs are another subtree than its name (a game's own: rac3's reads gameplay/): its stamp is that subtree's
    ToolCooker own(ToolStep{"own-step", "gameplay", 3}, tools);
    CHECK(own.version() == 3 && std::string(own.name()) == "own-step");
    const auto before = own.inputs(mod);
    put(mod / "own-step" / "x.json", "{}");
    CHECK(own.inputs(mod) == before);
    put(mod / "gameplay" / "level01.json", "{}");
    CHECK(own.inputs(mod) != before);

    std::printf("%s\n", g_fail == 0 ? "cook_tools: all checks passed" : "cook_tools: checks failed");
    return g_fail == 0 ? 0 : 1;
}

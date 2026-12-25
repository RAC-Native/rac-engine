// A game's saves moved between the port's card folder, a card image, PCSX2's folder card and a plain folder (transfer.h): the
// same bytes and times everywhere, nothing lost when something is replaced, nothing written when something is refused.
#include <rac/ps2_card/card_image.h>
#include <rac/ps2_card/folder_card.h>
#include <rac/platform/host_time.h>
#include <rac/ps2_card/product_dir.h>
#include <rac/ps2_card/transfer.h>

#include <check.h>

#include <chrono>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;
namespace pc = rac::ps2_card;

namespace {
const std::string kDir = "BASCUS-90001TEST", kPal = "BESCES-90002TEST";
using Files = std::map<std::string, std::string>;

pc::TransferGame game_at(const fs::path& memcard) {
    return {"test-native", {{"BASCUS-90001", "SCUS-90001", "ntsc-u", true}, {"BESCES-90002", "SCES-90002", "pal", false}}, memcard, {".pc"}};
}
struct Ran {
    int status;
    std::string out, err;
    bool has(const std::string& s) const { return out.find(s) != std::string::npos; }
};
Ran run(const pc::TransferGame& g, const std::vector<std::string>& args) {
    std::ostringstream out, err;
    const int s = pc::transfer_run(g, args, out, err);
    return {s, out.str(), err.str()};
}
void put(const fs::path& dir, const Files& files) {
    fs::create_directories(dir);
    for (const auto& [name, text] : files) std::ofstream(dir / name, std::ios::binary) << text;
}
Files get(const fs::path& dir) {
    Files out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::ifstream f(it->path(), std::ios::binary);
        std::stringstream s;
        s << f.rdbuf();
        out[it->path().filename().string()] = s.str();
    }
    return out;
}
Files get(const pc::Card& c, const std::string& dir) {
    Files out;
    std::vector<pc::Entry> list;
    if (c.list(dir, list) != pc::Status::Ok) return out;
    for (const pc::Entry& e : list) {
        std::vector<uint8_t> b;
        if (c.read_file(dir + "/" + e.name, b) == pc::Status::Ok) out[e.name] = std::string(b.begin(), b.end());
    }
    return out;
}
std::string bytes_of(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
std::size_t entries_in(const fs::path& p) {
    std::error_code ec;
    std::size_t n = 0;
    for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) ++n;
    return n;
}
}  // namespace

int main(int argc, char** argv) {
    const fs::path tmp = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "transfer_test";
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    const Files a = {{"icon.sys", "icon"}, {"save0.bin", std::string(5000, 'a')}, {"save1.bin", std::string("\0\xff\n\r", 4)}, {"empty", ""}};
    Files with_pc = a;
    with_pc["save0.pc"] = "ours";
    const fs::path mem1 = tmp / "one" / "memcard", mem2 = tmp / "two" / "memcard";
    const pc::TransferGame one = game_at(mem1), two = game_at(mem2);
    const std::string image = (tmp / "card.ps2").string();

    // nothing to export yet; an unknown card; wrong command lines
    CHECK(run(one, {"--save-export", image}).status == 1);
    CHECK(!fs::exists(image));
    CHECK(run(one, {"--save-import", image}).status == 1);
    CHECK(run(one, {"--save-import"}).status == 2);
    CHECK(run(one, {"--save-list", image, "--bogus"}).status == 2);
    CHECK(run(one, {"--force"}).status == 2);
    CHECK(run(one, {"--help"}).status == 0);

    // out to a new image: the port's own file left out, a write that never finished too
    put(mem1 / kDir, with_pc);
    put(mem1 / kDir, {{"save1.bin.tmp", "half"}});
    put(mem1 / "BASCUS-90009OTHER", {{"x", "another game's"}});
    fs::last_write_time(mem1 / kDir / "save0.bin", fs::file_time_type::clock::now() - std::chrono::hours(24 * 200));
    Ran r = run(one, {"--save-export", image});
    CHECK(r.status == 0);
    CHECK(r.has("\"changed\":true"));
    pc::CardImage img;
    CHECK(img.open(image) == pc::Status::Ok);
    CHECK(get(img, kDir) == a);
    std::vector<pc::Entry> root;
    img.list("", root);
    CHECK(root.size() == 1);
    // the same again: nothing written
    const std::string before = bytes_of(image);
    r = run(one, {"--save-export", image});
    CHECK(r.status == 0);
    CHECK(r.has("\"changed\":false"));
    CHECK(bytes_of(image) == before);
    CHECK(!fs::exists(image + ".bak"));

    // listed
    r = run(one, {"--save-list", image});
    CHECK(r.status == 0);
    CHECK(r.has("{\"dir\":\"" + kDir + "\",\"serial\":\"SCUS-90001\",\"region\":\"ntsc-u\",\"files\":4,\"bytes\":5008,"));
    CHECK(r.has("\"card\":\"image\",\"playable\":true}"));

    // into the second port: the same bytes, the same times (to the second)
    r = run(two, {"--save-import", image});
    CHECK(r.status == 0);
    CHECK(get(mem2 / kDir) == a);
    pc::ProductDir d1, d2;
    CHECK(d1.open(mem1) == pc::Status::Ok);
    CHECK(d2.open(mem2) == pc::Status::Ok);
    pc::Entry e1, e2;
    d1.stat(kDir + "/save0.bin", e1);
    d2.stat(kDir + "/save0.bin", e2);
    CHECK(e1.modified == e2.modified);
    CHECK(entries_in(tmp / "two") == 1);  // (no backup folder left behind)

    // every kind of card, with odd times: whole seconds (a time read a nanosecond early would be the second before), the last
    // nanoseconds of a second, midnights, a leap day, the hour a clock change repeats
    {
        const std::vector<std::time_t> times = {946684800, 951782399, 951782400, 1111111111, 1709164799, 1709164800, 1711846799, 1711846800,
                                                1729989000, 1729992600, 1729996200, 1735689599, 1735689600, 1767225599, 2147483647};
        CHECK(rac::platform::seconds_of(rac::platform::file_time_of(0)) == 0);
        for (std::time_t t = 1700000000; t < 1700020000; ++t) CHECK(rac::platform::seconds_of(rac::platform::file_time_of(t)) == t);
        const pc::TransferGame from = game_at(tmp / "times" / "memcard"), to = game_at(tmp / "times2" / "memcard");
        Files names;
        for (std::size_t i = 0; i < times.size(); ++i) names["save" + std::to_string(i) + ".bin"] = "x";
        put(from.memcard / kDir, names);
        const auto nearly = std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::milliseconds(999));
        for (std::size_t i = 0; i < times.size(); ++i)
            fs::last_write_time(from.memcard / kDir / ("save" + std::to_string(i) + ".bin"),
                                rac::platform::file_time_of(times[i]) + (i % 2 == 0 ? fs::file_time_type::duration::zero() : nearly));
        const fs::path folder = tmp / "times.ps2", plain = tmp / "times-plain";
        pc::FolderCard fc;
        CHECK(fc.format(folder) == pc::Status::Ok);
        fs::create_directories(plain);
        for (const std::string& card : {(tmp / "times-image.ps2").string(), folder.string(), plain.string()}) {
            CHECK(run(from, {"--save-export", card}).status == 0);
            fs::remove_all(to.memcard);
            CHECK(run(to, {"--save-import", card}).status == 0);
            pc::ProductDir p, q;
            CHECK(p.open(from.memcard) == pc::Status::Ok);
            CHECK(q.open(to.memcard) == pc::Status::Ok);
            for (std::size_t i = 0; i < times.size(); ++i) {
                const std::string name = kDir + "/save" + std::to_string(i) + ".bin";
                pc::Entry x, y;
                p.stat(name, x);
                q.stat(name, y);
                CHECK(x.modified == pc::time_from_host(times[i]));
                CHECK(y.modified == x.modified);
            }
        }
    }

    // saves there already: refused, untouched; with --force the old ones kept beside the card
    const Files b = {{"icon.sys", "icon"}, {"save0.bin", "newer"}};
    fs::remove_all(mem2 / kDir);
    put(mem2 / kDir, b);
    r = run(two, {"--save-import", image});
    CHECK(r.status == 1);
    CHECK(r.out.empty());
    CHECK(get(mem2 / kDir) == b);
    r = run(two, {"--save-import", image, "--force"});
    CHECK(r.status == 0);
    CHECK(r.has("\"backup\":"));
    CHECK(get(mem2 / kDir) == a);
    CHECK(entries_in(mem2) == 1);
    const fs::path backups = tmp / "two" / "memcard-backup";
    CHECK(entries_in(backups) == 1);
    CHECK(get(fs::directory_iterator(backups)->path()) == b);

    // the port's own files beside its card for the saves replaced: put away with them, nothing else moved
    {
        const fs::path home = tmp / "four";
        pc::TransferGame four = game_at(home / "memcard");
        four.beside_endings = {".pc"};
        put(home / "memcard" / kDir, b);
        put(home, {{kDir + "-save0.pc", "old"}, {kDir + "-save0.txt", "x"}, {"OTHER-save0.pc", "y"}, {"settings.txt", "z"}});
        CHECK(run(four, {"--save-import", image}).status == 1);
        CHECK(fs::exists(home / (kDir + "-save0.pc")));
        CHECK(run(four, {"--save-import", image, "--force"}).status == 0);
        CHECK(get(home / "memcard" / kDir) == a);
        CHECK(!fs::exists(home / (kDir + "-save0.pc")));
        CHECK(fs::exists(home / (kDir + "-save0.txt")));
        CHECK(fs::exists(home / "OTHER-save0.pc"));
        CHECK(fs::exists(home / "settings.txt"));
        CHECK(entries_in(home / "memcard-backup") == 2);
        int put_away = 0;
        for (const auto& e : fs::directory_iterator(home / "memcard-backup"))
            if (fs::exists(e.path() / (kDir + "-save0.pc"))) ++put_away;
        CHECK(put_away == 1);
    }

    // out over other saves on the image: refused, then forced with the whole old card kept
    fs::remove_all(mem2 / kDir);
    put(mem2 / kDir, b);
    CHECK(run(two, {"--save-export", image}).status == 1);
    CHECK(bytes_of(image) == before);
    CHECK(run(two, {"--save-export", image, "--force"}).status == 0);
    pc::CardImage after;
    CHECK(after.open(image) == pc::Status::Ok);
    CHECK(get(after, kDir) == b);
    CHECK(bytes_of(image + ".bak") == before);

    // PCSX2's folder card: out, in, and replaced with the old ones beside it
    const fs::path folder = tmp / "Mcd001.ps2";
    pc::FolderCard fc;
    CHECK(fc.format(folder) == pc::Status::Ok);
    CHECK(run(one, {"--save-export", folder.string()}).status == 0);
    CHECK(fc.open(folder) == pc::Status::Ok);
    CHECK(get(fc, kDir) == a);
    CHECK(run(two, {"--save-export", folder.string()}).status == 1);
    CHECK(run(two, {"--save-export", folder.string(), "--force"}).status == 0);
    CHECK(fc.open(folder) == pc::Status::Ok);
    CHECK(get(fc, kDir) == b);
    CHECK(get(fs::directory_iterator(tmp / "Mcd001.ps2-backup")->path()) == a);
    CHECK(run(two, {"--save-import", folder.string(), "--force"}).status == 0);
    CHECK(get(mem2 / kDir) == b);

    // a plain folder of save folders, or the save's own folder; the port's own file goes with it
    const fs::path plain = tmp / "plain";
    fs::create_directories(plain);
    CHECK(run(one, {"--save-export", plain.string()}).status == 0);
    CHECK(get(plain / kDir) == with_pc);
    const fs::path mem3 = tmp / "three" / "memcard";
    CHECK(run(game_at(mem3), {"--save-import", (plain / kDir).string()}).status == 0);
    CHECK(get(mem3 / kDir) == with_pc);

    // the other region: listed, never imported; alone on a card it is said why
    put(plain / kPal, {{"save0.bin", "pal"}});
    r = run(one, {"--save-list", plain.string()});
    CHECK(r.has("\"region\":\"pal\""));
    CHECK(r.has("\"playable\":false"));
    fs::remove_all(mem3);
    CHECK(run(game_at(mem3), {"--save-import", plain.string()}).status == 0);
    CHECK(!fs::exists(mem3 / kPal));
    fs::remove_all(plain / kDir);
    r = run(game_at(mem3), {"--save-import", plain.string(), "--force"});
    CHECK(r.status == 1);
    CHECK(r.err.find("SCES-90002") != std::string::npos);

    // the port's own card given as the other card; a damaged image; no room
    CHECK(run(one, {"--save-import", mem1.string()}).status == 1);
    CHECK(run(one, {"--save-export", mem1.string()}).status == 1);
    std::ofstream(tmp / "bad.ps2", std::ios::binary) << "not a card";
    CHECK(run(one, {"--save-export", (tmp / "bad.ps2").string(), "--force"}).status == 1);
    CHECK(bytes_of(tmp / "bad.ps2") == "not a card");
    put(mem1 / kDir, {{"big", std::string(9u << 20, 'x')}});
    const std::string full = bytes_of(image);
    r = run(one, {"--save-export", image, "--force"});
    CHECK(r.status == 1);
    CHECK(r.err.find("no room") != std::string::npos);
    CHECK(bytes_of(image) == full);
    r = run(one, {"--save-export", (tmp / "new.ps2").string()});
    CHECK(r.status == 1);
    CHECK(!fs::exists(tmp / "new.ps2"));

    fs::remove_all(tmp);
    return finish("transfer_test");
}

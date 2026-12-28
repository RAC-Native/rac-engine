#include <rac/ps2_card/transfer.h>

#include <rac/ps2_card/card.h>
#include <rac/ps2_card/card_image.h>
#include <rac/ps2_card/folder_card.h>
#include <rac/platform/host_time.h>
#include <rac/ps2_card/product_dir.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <exception>
#include <ostream>
#include <system_error>
#include <tuple>
#include <utility>

namespace rac::ps2_card {

namespace {

namespace fs = std::filesystem;

struct Failure {
    int status;
    std::string why;
};

// ---- text ----

std::string text_of(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
// (the arguments are UTF-8 on every system, as the output is)
fs::path path_of(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string json_str(const std::string& s) {
    std::string o = "\"";
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') {
            o += '\\';
            o += ch;
        } else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else {
            o += ch;
        }
    }
    return o + "\"";
}

class Json {
public:
    Json& str(const char* k, const std::string& v) { return raw(k, json_str(v)); }
    Json& num(const char* k, unsigned long long v) { return raw(k, std::to_string(v)); }
    Json& boolean(const char* k, bool v) { return raw(k, v ? "true" : "false"); }
    std::string line() const { return "{" + s_ + "}\n"; }

private:
    Json& raw(const char* k, const std::string& v) {
        s_ += (s_.empty() ? "" : ",") + json_str(k) + ":" + v;
        return *this;
    }
    std::string s_;
};

bool ends_with(const std::string& s, const std::string& end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

auto key_of(const Time& t) { return std::make_tuple(t.year, t.month, t.day, t.hour, t.min, t.sec); }

std::string time_text(const Time& t) {
    char b[32];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d", t.year, t.month, t.day, t.hour, t.min, t.sec);
    return b;
}

// ---- cards ----

struct OpenCard {
    enum class Kind { Image, Folder, Host } kind = Kind::Host;
    fs::path root;         // the card's file or folder
    std::string only_dir;  // the game's directory given itself: only that one
    CardImage image;
    FolderCard folder;
    ProductDir host;
    Card* card = nullptr;
    const char* kind_name() const { return kind == Kind::Image ? "image" : kind == Kind::Folder ? "folder" : "host"; }
};

const Release* release_of(const TransferGame& game, const std::string& dir) {
    for (const Release& r : game.releases)
        if (dir.compare(0, r.prefix.size(), r.prefix) == 0) return &r;
    return nullptr;
}

void open_card(const TransferGame& game, const fs::path& path, OpenCard& c) {
    std::error_code ec;
    c.root = path;
    if (!fs::exists(path, ec)) throw Failure{1, text_of(path) + ": no such file or folder"};
    if (fs::is_regular_file(path, ec)) {
        const Status s = c.image.open(path);
        if (s != Status::Ok) throw Failure{1, text_of(path) + ": not a memory card image (" + status_name(s) + ")"};
        c.kind = OpenCard::Kind::Image;
        c.card = &c.image;
        return;
    }
    if (!fs::is_directory(path, ec)) throw Failure{1, text_of(path) + ": neither a file nor a folder"};
    c.root = fs::absolute(path, ec).lexically_normal();
    if (c.root.filename().empty()) c.root = c.root.parent_path();
    if (!FolderCard::looks_like(c.root) && release_of(game, text_of(c.root.filename())) != nullptr) {
        c.only_dir = text_of(c.root.filename());  // (its parent is the card)
        c.root = c.root.parent_path();
    }
    if (FolderCard::looks_like(c.root)) {
        const Status s = c.folder.open(c.root);
        if (s != Status::Ok) throw Failure{1, text_of(c.root) + ": not a usable folder memory card (" + status_name(s) + ")"};
        c.kind = OpenCard::Kind::Folder;
        c.card = &c.folder;
        return;
    }
    const Status s = c.host.open(c.root);
    if (s != Status::Ok) throw Failure{1, text_of(c.root) + ": cannot be read (" + status_name(s) + ")"};
    c.kind = OpenCard::Kind::Host;
    c.card = &c.host;
}

// A product directory as found on a card
struct Save {
    const Release* release = nullptr;
    std::string dir;
    std::vector<Entry> entries;
    std::vector<std::vector<uint8_t>> data;  // (each entry's; empty until read_save)
    unsigned long long bytes = 0;
    Time modified;  // the newest file's
};

std::vector<Save> saves_on(const TransferGame& game, const OpenCard& c) {
    std::vector<Entry> root;
    const Status s = c.card->list("", root);
    if (s != Status::Ok) throw Failure{1, text_of(c.root) + ": cannot be listed (" + status_name(s) + ")"};
    std::vector<Save> out;
    for (const Entry& e : root) {
        const Release* const r = release_of(game, e.name);
        if (!e.is_dir || r == nullptr || (!c.only_dir.empty() && c.only_dir != e.name)) continue;
        Save v;
        v.release = r;
        v.dir = e.name;
        const Status l = c.card->list(e.name, v.entries);
        if (l != Status::Ok) throw Failure{1, e.name + ": cannot be listed (" + status_name(l) + ")"};
        // (a write that never finished, on a host folder: not a save's file)
        std::erase_if(v.entries, [&](const Entry& f) { return c.kind != OpenCard::Kind::Image && !f.is_dir && ends_with(f.name, ".tmp"); });
        if (v.entries.empty()) continue;
        v.modified = v.entries[0].modified;
        for (const Entry& f : v.entries) {
            if (!f.is_dir) v.bytes += f.size;
            if (key_of(f.modified) > key_of(v.modified)) v.modified = f.modified;
        }
        out.push_back(std::move(v));
    }
    std::sort(out.begin(), out.end(), [](const Save& a, const Save& b) { return a.dir < b.dir; });
    return out;
}

// Every file of the directory read, before anything is written
void read_save(const OpenCard& c, Save& v) {
    v.data.resize(v.entries.size());
    for (std::size_t i = 0; i < v.entries.size(); ++i) {
        const std::string path = v.dir + "/" + v.entries[i].name;
        if (v.entries[i].is_dir) throw Failure{1, path + ": a folder inside a save, which no game of this kind makes: nothing copied"};
        const Status s = c.card->read_file(path, v.data[i]);
        if (s != Status::Ok) throw Failure{1, path + ": cannot be read (" + status_name(s) + "): nothing copied"};
    }
}

bool same_content(const Save& a, const Save& b) {
    if (a.entries.size() != b.entries.size()) return false;
    for (std::size_t i = 0; i < a.entries.size(); ++i) {
        std::size_t k = 0;
        while (k < b.entries.size() && b.entries[k].name != a.entries[i].name) ++k;
        if (k == b.entries.size() || a.data[i] != b.data[k]) return false;
    }
    return true;
}

// ---- host folders ----

void check(bool ok, const fs::path& p, const char* what) {
    if (!ok) throw Failure{1, text_of(p) + ": " + what};
}

// The time a file has on its card given to its host copy (the card keeps the local time). No date on the card (a blank entry), or
// one the host refuses: the file keeps its own
void keep_time(const fs::path& file, const Time& t) {
    if (t.year < 1970 || t.year > 2200 || t.month < 1 || t.month > 12 || t.day < 1 || t.day > 31) return;
    std::tm tm{};
    tm.tm_year = t.year - 1900;
    tm.tm_mon = t.month - 1;
    tm.tm_mday = t.day;
    tm.tm_hour = t.hour;
    tm.tm_min = t.min;
    tm.tm_sec = t.sec;
    tm.tm_isdst = -1;
    const std::time_t at = std::mktime(&tm);
    if (at == static_cast<std::time_t>(-1)) return;
    std::error_code ec;
    fs::last_write_time(file, platform::file_time_of(at), ec);
}

// The save's files as a new host folder `to` (which must not exist), each with the time it has on its card
void write_host(const Save& v, const fs::path& to) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    check(fs::create_directory(to, ec), to, "cannot be made");
    ProductDir d;
    check(d.open(to) == Status::Ok, to, "cannot be opened");
    for (std::size_t i = 0; i < v.entries.size(); ++i) {
        const fs::path file = to / path_of(v.entries[i].name);
        const Status s = d.write_file(v.entries[i].name, v.data[i]);
        if (s != Status::Ok) throw Failure{1, text_of(file) + ": not written (" + status_name(s) + ")"};
        keep_time(file, v.entries[i].modified);
    }
}

// A name in `folder` not taken yet: `<dir>-YYYYMMDD-HHMMSS`, with a number when needed
fs::path backup_place(const fs::path& folder, const std::string& dir) {
    const Time t = time_now();
    char b[32];
    std::snprintf(b, sizeof b, "-%04d%02d%02d-%02d%02d%02d", t.year, t.month, t.day, t.hour, t.min, t.sec);
    std::error_code ec;
    for (int n = 1;; ++n) {
        const fs::path p = folder / path_of(dir + b + (n == 1 ? std::string() : "-" + std::to_string(n)));
        if (!fs::exists(p, ec)) return p;
    }
}
// Where the saves replaced on a card kept as a host folder go: beside it, never inside (the games look through their card)
fs::path backups_of(const fs::path& card) {
    fs::path p = card;
    p += "-backup";
    return p;
}

// The port's own files for the saves of `dir`, beside its card
std::vector<fs::path> beside_of(const TransferGame& game, const std::string& dir) {
    std::vector<fs::path> found;
    std::error_code ec;
    const fs::path folder = fs::absolute(game.memcard, ec).parent_path();
    for (fs::directory_iterator it(folder, ec), last; !ec && it != last; it.increment(ec)) {
        std::error_code e;
        const std::string name = text_of(it->path().filename());
        if (it->is_regular_file(e) && name.compare(0, dir.size() + 1, dir + "-") == 0 &&
            std::any_of(game.beside_endings.begin(), game.beside_endings.end(), [&](const std::string& end) { return ends_with(name, end); }))
            found.push_back(it->path());
    }
    return found;
}

// ---- the commands ----

struct Args {
    std::string command, card, dir;
    bool force = false;
};

Args parse(const std::vector<std::string>& a) {
    Args o;
    const auto value = [&](std::size_t& i) -> const std::string& {
        if (i + 1 >= a.size()) throw Failure{2, a[i] + " needs a value"};
        return a[++i];
    };
    for (std::size_t i = 0; i < a.size(); ++i) {
        const std::string k = a[i];
        if (is_transfer_command(k)) {
            if (!o.command.empty()) throw Failure{2, "one command at a time (" + o.command + ", " + k + ")"};
            o.command = k;
            o.card = value(i);
        } else if (k == "--dir") {
            o.dir = value(i);
        } else if (k == "--force") {
            o.force = true;
        } else {
            throw Failure{2, "unknown option: " + k};
        }
    }
    if (o.command.empty()) throw Failure{2, "no command (--save-list, --save-import or --save-export)"};
    return o;
}

Json described(const Save& v) {
    Json j;
    j.str("dir", v.dir).str("serial", v.release->serial).str("region", v.release->region).num("files", v.entries.size());
    j.num("bytes", v.bytes).str("modified", time_text(v.modified));
    return j;
}

void keep_asked(std::vector<Save>& saves, const Args& a) {
    if (a.dir.empty()) return;
    std::erase_if(saves, [&](const Save& v) { return v.dir != a.dir; });
    if (saves.empty()) throw Failure{1, a.dir + ": not on the card"};
}

int cmd_list(const TransferGame& game, const Args& a, std::ostream& out) {
    OpenCard c;
    open_card(game, path_of(a.card), c);
    for (const Save& v : saves_on(game, c)) {
        if (!a.dir.empty() && a.dir != v.dir) continue;
        out << described(v).str("card", c.kind_name()).boolean("playable", v.release->playable).line();
    }
    return 0;
}

int cmd_import(const TransferGame& game, const Args& a, std::ostream& out) {
    OpenCard from;
    open_card(game, path_of(a.card), from);
    std::error_code ec;
    if (fs::equivalent(from.root, game.memcard, ec)) throw Failure{1, text_of(from.root) + ": that is this game's own card already"};
    std::vector<Save> saves = saves_on(game, from);
    keep_asked(saves, a);
    if (saves.empty()) throw Failure{1, text_of(from.root) + ": no saves of this game on that card"};
    const Release* other = nullptr;
    for (const Save& v : saves)
        if (!v.release->playable) other = v.release;
    std::erase_if(saves, [](const Save& v) { return !v.release->playable; });
    if (saves.empty())
        throw Failure{1, text_of(from.root) + ": only saves of another release of the game (" + other->serial + ", " + other->region +
                             "), which this version does not read"};
    // everything read, and every place checked, before anything is written
    std::vector<bool> there(saves.size());
    for (std::size_t i = 0; i < saves.size(); ++i) {
        read_save(from, saves[i]);
        there[i] = fs::exists(game.memcard / path_of(saves[i].dir), ec);
        if (there[i] && !a.force)
            throw Failure{1, saves[i].dir + ": this game has saves already (--force replaces them, the old ones kept in " +
                                 text_of(backups_of(game.memcard)) + "): nothing imported"};
    }
    fs::create_directories(game.memcard, ec);
    check(fs::is_directory(game.memcard, ec), game.memcard, "the card's folder cannot be made");
    const fs::path backups = backups_of(game.memcard);
    for (std::size_t i = 0; i < saves.size(); ++i) {
        // made whole beside the card, then renamed into it: never half a save there
        const fs::path to = game.memcard / path_of(saves[i].dir), incoming = backups / "incoming";
        fs::remove_all(incoming, ec);  // (an import that never finished)
        write_host(saves[i], incoming);
        fs::path kept;
        if (there[i]) {
            kept = backup_place(backups, saves[i].dir);
            fs::rename(to, kept, ec);
            check(!ec, to, "the saves there cannot be moved away (is the game running?): nothing imported");
        }
        fs::rename(incoming, to, ec);
        if (ec) {
            std::error_code back;
            if (there[i]) fs::rename(kept, to, back);
            throw Failure{1, text_of(to) + ": cannot be written"};
        }
        if (const std::vector<fs::path> own = beside_of(game, saves[i].dir); !own.empty()) {
            const fs::path away = backup_place(backups, saves[i].dir + "-beside");
            fs::create_directories(away, ec);
            for (const fs::path& f : own) {
                fs::rename(f, away / f.filename(), ec);
                check(!ec, f, "belongs to the saves replaced and cannot be moved away: remove it (the saves are imported)");
            }
        }
        Json j = described(saves[i]);
        j.str("card", from.kind_name()).str("imported", text_of(to));
        if (there[i]) j.str("backup", text_of(kept));
        out << j.line();
    }
    fs::remove(backups, ec);  // (only when empty)
    return 0;
}

int cmd_export(const TransferGame& game, const Args& a, std::ostream& out) {
    std::error_code ec;
    if (!fs::is_directory(game.memcard, ec)) throw Failure{1, text_of(game.memcard) + ": this game has no saves yet"};
    OpenCard mine;
    open_card(game, game.memcard, mine);
    std::vector<Save> saves = saves_on(game, mine);
    keep_asked(saves, a);
    if (saves.empty()) throw Failure{1, text_of(mine.root) + ": this game has no saves yet"};
    // the card: a `.ps2` file that is not there yet is made, a new formatted card
    const fs::path path = path_of(a.card);
    OpenCard to;
    if (!fs::exists(path, ec) && path.extension() == ".ps2") {
        check(to.image.format() == Status::Ok, path, "cannot be made");
        to.root = path;
        to.kind = OpenCard::Kind::Image;
        to.card = &to.image;
    } else {
        open_card(game, path, to);
    }
    if (fs::equivalent(to.root, mine.root, ec)) throw Failure{1, text_of(to.root) + ": that is this game's own card already"};
    struct Work {
        Save old;
        bool there = false, same = false;
        fs::path backup;
    };
    std::vector<Work> work(saves.size());
    std::vector<Save> on_card = saves_on(game, to);
    for (std::size_t i = 0; i < saves.size(); ++i) {
        Save& v = saves[i];
        if (!to.only_dir.empty() && to.only_dir != v.dir) throw Failure{1, to.only_dir + ": another save's folder (" + v.dir + " is exported): give the card"};
        if (to.kind != OpenCard::Kind::Host)
            std::erase_if(v.entries, [&](const Entry& e) {
                return std::any_of(game.own_endings.begin(), game.own_endings.end(), [&](const std::string& end) { return ends_with(e.name, end); });
            });
        read_save(mine, v);
        v.bytes = 0;
        for (const auto& d : v.data) v.bytes += d.size();
        for (Save& o : on_card) {
            if (o.dir != v.dir) continue;
            work[i].there = true;
            work[i].old = std::move(o);
            read_save(to, work[i].old);
            work[i].same = same_content(v, work[i].old);
        }
        if (work[i].there && !work[i].same && !a.force)
            throw Failure{1, v.dir + ": the card has other saves of this game (--force replaces them, the old ones kept beside the card): nothing exported"};
    }
    // the ones replaced, kept: an image as a whole (CardImage::save's .bak), else each folder copied beside the card
    if (to.kind != OpenCard::Kind::Image)
        for (Work& w : work)
            if (w.there && !w.same) {
                w.backup = backup_place(backups_of(to.root), w.old.dir);
                write_host(w.old, w.backup);
            }
    const auto must = [&](Status s, const std::string& what) {
        if (s == Status::Ok) return;
        const std::string end = to.kind == OpenCard::Kind::Image ? "): nothing exported" : "): the card's saves of this game are not whole; the old ones are beside the card";
        throw Failure{1, what + ": not written (" + (s == Status::NoRoom ? "no room on the card" : status_name(s)) + end};
    };
    bool changed = false;
    for (std::size_t i = 0; i < saves.size(); ++i) {
        const Save& v = saves[i];
        if (work[i].same) continue;
        changed = true;
        to.card->set_clock(v.modified);
        if (work[i].there) {
            for (const Entry& e : work[i].old.entries) must(to.card->remove(v.dir + "/" + e.name), v.dir + "/" + e.name);
        } else {
            Entry e;
            if (to.card->stat(v.dir, e) != Status::Ok) must(to.card->make_dir(v.dir), v.dir);  // (an empty one is not a save: used as it is)
        }
        for (std::size_t k = 0; k < v.entries.size(); ++k) {
            to.card->set_clock(v.entries[k].modified);
            must(to.card->write_file(v.dir + "/" + v.entries[k].name, v.data[k]), v.dir + "/" + v.entries[k].name);
            if (to.kind == OpenCard::Kind::Host) keep_time(to.root / path_of(v.dir) / path_of(v.entries[k].name), v.entries[k].modified);
        }
    }
    if (to.kind == OpenCard::Kind::Image && changed) must(to.image.save(to.root), text_of(to.root));
    for (std::size_t i = 0; i < saves.size(); ++i) {
        Json j = described(saves[i]);
        j.str("card", to.kind_name()).str("exported", text_of(to.root)).boolean("changed", !work[i].same);
        if (!work[i].backup.empty()) j.str("backup", text_of(work[i].backup));
        out << j.line();
    }
    return 0;
}

}  // namespace

bool is_transfer_command(const std::string& arg) { return arg == "--save-list" || arg == "--save-import" || arg == "--save-export"; }

void transfer_usage(const TransferGame& game, std::ostream& out) {
    const std::string& p = game.program;
    out << "Saves (the game is not started):\n"
        << "  " << p << " --save-list <card> [--dir <name>]\n"
        << "      one JSON line per save folder of this game on the card: its name, disc, region, files, bytes, time, and\n"
        << "      whether this version reads it (playable)\n"
        << "  " << p << " --save-import <card> [--dir <name>] [--force]\n"
        << "      the card's saves into this game's own; saves already there are replaced only with --force, and kept in\n"
        << "      " << text_of(backups_of(game.memcard)) << "\n"
        << "  " << p << " --save-export <card> [--dir <name>] [--force]\n"
        << "      this game's saves onto the card; other saves of this game there are replaced only with --force, and kept\n"
        << "      (an image's as a .bak of the whole card). A .ps2 file that does not exist is made, a new card\n"
        << "  <card>: a card image (.ps2, 8 MB), a PCSX2 folder memory card, or a folder holding the save folders.\n"
        << "  Close the emulator first: it keeps its own copy of the card.\n";
}

int transfer_run(const TransferGame& game, const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    try {
        for (const std::string& k : args)
            if (k == "--help" || k == "-h") {
                transfer_usage(game, out);
                return 0;
            }
        const Args a = parse(args);
        if (a.command == "--save-list") return cmd_list(game, a, out);
        if (a.command == "--save-import") return cmd_import(game, a, out);
        return cmd_export(game, a, out);
    } catch (const Failure& f) {
        err << game.program << ": " << f.why << "\n";
        return f.status;
    } catch (const std::exception& e) {
        err << game.program << ": " << e.what() << "\n";
        return 1;
    }
}

}  // namespace rac::ps2_card

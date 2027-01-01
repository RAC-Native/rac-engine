// rac/ps2/memcard.cpp (group memcard): the virtual memory card behind the games' libmc, one for rac1, rac3 and Deadlocked (their
// libmc.cpp were this file but for a few lines). RAC_KNOB_MEMCARD_DOTS, the .cpp's own: 1 (unset) a directory's listing starts with
// "." and "..", as a PS2 card's (rac3: its check of the save directory counts them); 0 without (rac1, Deadlocked).
#include <rac/ps2/memcard.h>

#include <rac/core/env.h>
#include <rac/platform/host_time.h>
#include <rac/platform/platform.h>
#include <rac/ps2/ee_memory.h>
#if !defined(RAC_KNOB_MEMCARD_DOTS)
#define RAC_KNOB_MEMCARD_DOTS 1
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <vector>

namespace RAC_PS2_NS {

namespace {
namespace fs = std::filesystem;

constexpr int32_t NO_CARD = -10, CHANGED = -1, UNFORMATTED = -2, NO_ROOM = -3, NOT_FOUND = -4, DENIED = -5, NOT_EMPTY = -6, TOO_MANY = -7;
constexpr int32_t BUSY = -200;
constexpr int32_t CLUSTERS = 8000;  // an 8 MB card's free clusters (1 KB) when empty
constexpr int32_t MAX_FDS = 16;

struct Entry {
    bool dir = false;
    std::vector<uint8_t> data;
    uint64_t order = 0;     // creation order (a directory's listing order)
    std::time_t created = 0, modified = 0;
    bool unread = false;    // on the host, but it could not be read: shown, never written over nor deleted
    uint64_t host_size = 0;  // (unread) the file's size there
    uint64_t size() const { return unread ? host_size : data.size(); }
};

struct OpenFile {
    bool used = false;
    std::string path;
    uint32_t pos = 0;
    int32_t mode = 0;
    bool kept = false;  // (mc_card_keep_saves) the file is left as it is: its writes are taken and go to `made` alone
    std::vector<uint8_t> made;
    uint32_t read_to = 0;  // (the furthest byte read; its writes, one of them refused: for tell_closed)
    bool wrote = false, failed = false;
};

struct Card {
    bool present = false;
    bool seen = false;       // GetInfo answered once since it was inserted
    bool formatted = true;
    std::string host;        // the backing directory ("" in memory only)
    bool unread = false;     // the backing directory itself could not be read: nothing is made in it
    std::map<std::string, Entry> entries;  // "DIR/FILE" (no leading '/')
    std::string cwd;         // the current directory ("" the root)
    uint64_t next_order = 1;
    OpenFile fds[MAX_FDS];
    std::vector<std::string> listing;  // GetDir's matches, and the next one to give
    size_t listed = 0;
    std::vector<std::string> shown;    // folders shown from another place (mc_card_show_folder): never written back
};

struct Pending {
    bool on = false;
    int32_t cmd = 0, result = 0;
};

Card g_card;
Pending g_mc;
std::function<void(SaveEvent, const std::string&, const fs::path&)> g_on_save;  // (mc_card_on_save)
Card g_snap_card;           // testing: a copy of the card, put back before the port's run
Pending g_snap_mc;
bool g_keep = false;        // mc_card_keep_saves
uint32_t g_trace = 0;       // testing: an EE word holding a hash of the calls made (0: none)

// orig: (host) mc_card_keep_saves's, <PREFIX>MEMCARD_KEEP=0 / 1 in its place
bool keep_saves() {
    static const char* const env = std::getenv(RAC_ENV("MEMCARD_KEEP"));
    return env != nullptr ? std::atoi(env) != 0 : g_keep;
}

// orig: (host) testing: <PREFIX>MEMCARD_LOG=1 a line in the log for each file opened and each write
bool log_on() {
    static const char* const env = std::getenv(RAC_ENV("MEMCARD_LOG"));
    return env != nullptr && std::atoi(env) != 0;
}

// orig: (host) testing
void trace(uint32_t a, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0, uint32_t e = 0) {
    if (g_trace == 0) return;
    uint32_t h = ee_read<uint32_t>(g_trace);
    for (uint32_t v : {a, b, c, d, e}) h = (h ^ v) * 0x01000193u;
    ee_write<uint32_t>(g_trace, h);
}

// orig: (host)
std::string ee_string(uint32_t a) {
    std::string s;
    if (a == 0) return s;
    for (uint32_t i = 0; i < 0x400; ++i) {
        const char c = static_cast<char>(ee_read<uint8_t>(a + i));
        if (c == 0) break;
        s.push_back(c);
    }
    return s;
}

// orig: (host) a card path made absolute (from the current directory) and normal: "A/B"; false
// when it climbs above the root
bool resolve(const std::string& name, std::string& out) {
    std::vector<std::string> parts;
    auto push = [&parts](const std::string& s) -> bool {
        size_t i = 0;
        while (i <= s.size()) {
            const size_t j = s.find('/', i);
            const std::string p = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
            // (a name the host's file system would read as a path of its own, Windows' `\` and `C:`: a PS2 card has none)
            if (p.find_first_of("\\:") != std::string::npos) return false;
            if (p == "..") {
                if (parts.empty()) return false;
                parts.pop_back();
            } else if (!p.empty() && p != ".") {
                parts.push_back(p);
            }
            if (j == std::string::npos) break;
            i = j + 1;
        }
        return true;
    };
    if (name.empty() || name[0] != '/') {
        if (!push(g_card.cwd)) return false;
    }
    if (!push(name)) return false;
    out.clear();
    for (size_t i = 0; i < parts.size(); ++i) out += (i != 0 ? "/" : "") + parts[i];
    return true;
}

// orig: (host)
std::string parent_of(const std::string& p) {
    const size_t k = p.rfind('/');
    return k == std::string::npos ? std::string() : p.substr(0, k);
}

// orig: (host)
bool dir_exists(const std::string& p) {
    if (p.empty()) return true;
    const auto it = g_card.entries.find(p);
    return it != g_card.entries.end() && it->second.dir;
}

// orig: (host) a path in a folder shown from another place: the card's in memory only
bool shown_path(const std::string& p) {
    const std::string top = p.substr(0, p.find('/'));
    return std::find(g_card.shown.begin(), g_card.shown.end(), top) != g_card.shown.end();
}

// orig: (host) files by the KB, a directory's entries two to a KB; a folder shown from another place takes no room
int32_t used_clusters() {
    int32_t n = 0;
    std::map<std::string, int32_t> in_dir;
    for (const auto& [k, e] : g_card.entries) {
        if (shown_path(k)) continue;
        if (!e.dir) n += static_cast<int32_t>((e.size() + 1023) / 1024);
        ++in_dir[parent_of(k)];
    }
    for (const auto& [k, e] : g_card.entries)
        if (e.dir && !shown_path(k)) n += (in_dir[k] + 2 + 1) / 2;
    return n;
}

// orig: (host)
fs::path host_path(const std::string& p) { return fs::path(g_card.host) / p; }

// orig: (host) the file as the card has it; false when the host could not write it (the old file is left whole: the caller
// answers the game with an error, so it does not say "saved")
bool host_write(const std::string& p) {
    if (g_card.host.empty() || shown_path(p)) return true;
    const Entry& e = g_card.entries[p];
    // (through a temporary file renamed over the old one: a crash or a full disk during a save never leaves half a file)
    if (rac::platform::write_file_replace(host_path(p), e.data.data(), e.data.size())) return true;
    std::fprintf(stderr, "[memcard] cannot write %s\n", host_path(p).string().c_str());
    return false;
}

// orig: (host) false when the host could not make the directory
bool host_mkdir(const std::string& p) {
    if (g_card.host.empty() || shown_path(p)) return true;
    std::error_code ec;
    fs::create_directories(host_path(p), ec);
    if (!ec) return true;
    std::fprintf(stderr, "[memcard] cannot make %s\n", host_path(p).string().c_str());
    return false;
}

// orig: (host) false when it is still there (a file held by another program, a directory that cannot be written)
bool host_remove(const std::string& p) {
    if (g_card.host.empty() || shown_path(p)) return true;
    std::error_code ec;
    if (const auto it = g_card.entries.find(p); it != g_card.entries.end() && it->second.dir) {
        std::vector<fs::path> left;  // (writes that never finished, which the card does not show: host_write's temporary files)
        for (fs::directory_iterator f(host_path(p), ec); !ec && f != fs::directory_iterator(); f.increment(ec))
            if (f->path().extension() == ".tmp") left.push_back(f->path());
        for (const fs::path& f : left) fs::remove(f, ec);
    }
    fs::remove(host_path(p), ec);  // (not there: no error)
    if (!ec) return true;
    std::fprintf(stderr, "[memcard] cannot delete %s\n", host_path(p).string().c_str());
    return false;
}

// orig: (host) a file read whole; false when any of it could not be
bool read_whole(const fs::path& path, std::vector<uint8_t>& out) {
    out.clear();
    std::FILE* f = rac::platform::open_file(path, "rb");
    if (f == nullptr) return false;
    uint8_t part[16384];
    for (size_t n; (n = std::fread(part, 1, sizeof part, f)) != 0;) out.insert(out.end(), part, part + n);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    if (!ok) out.clear();
    return ok;
}

// orig: (host) an entry there but not read at the insert, tried again (another program may have held the file for a moment);
// false while it still cannot be: the good save on the host must not be written over from the empty one here
bool readable(const std::string& p, Entry& e) {
    if (!e.unread) return true;
    if (e.dir || g_card.host.empty() || shown_path(p) || !read_whole(host_path(p), e.data)) return false;
    e.unread = false;
    return true;
}

// orig: (host) whether the directory `p` ("" the card's own) was read: in one that was not, a new file could be written over one
// that is there
bool dir_read(const std::string& p) {
    if (p.empty()) return !g_card.unread;
    const auto it = g_card.entries.find(p);
    return it == g_card.entries.end() || !it->second.unread;
}

// orig: (host) the directory `at` ("" + its files' names under `prefix`) read into `found`, and those in it. A link to a folder is
// followed at the card's top only (a game's folder kept elsewhere, a synced one): one further down could lead back up. False when
// it could not be read to its end
bool load_dir(const fs::path& at, const std::string& prefix, bool top, std::vector<std::pair<std::string, Entry>>& found) {
    std::error_code ec;
    fs::directory_iterator it(at, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const fs::path& path = it->path();
        const std::string name = prefix + path.filename().generic_string();
        std::error_code e1, e2;
        Entry e;
        e.dir = it->is_directory(e1);
        if (e.dir && !top && it->is_symlink(e2)) continue;
        if (!e.dir && path.extension() == ".tmp") continue;  // (a write that never finished: host_write's temporary file)
        const auto t = fs::last_write_time(path, e1);
        if (e1) {
            e.created = e.modified = std::time(nullptr);
        } else {
            e.created = e.modified = rac::platform::seconds_of(t);
        }
        const size_t mine = found.size();
        found.emplace_back(name, std::move(e));
        const bool read = found[mine].second.dir ? load_dir(path, name + "/", false, found) : read_whole(path, found[mine].second.data);
        if (read) continue;
        found[mine].second.unread = true;
        if (!found[mine].second.dir) {
            const auto size = fs::file_size(path, e2);
            found[mine].second.host_size = e2 ? 0 : size;
        }
        std::fprintf(stderr, "[memcard] cannot read %s: it is left as it is\n", path.string().c_str());
    }
    return !ec;
}

// orig: (host) the card's tree read from the directory; false when the directory itself could not be read
bool host_load(const fs::path& root, const std::string& under = {}) {
    std::vector<std::pair<std::string, Entry>> found;
    if (!under.empty()) {
        Entry d;
        d.dir = true;
        found.emplace_back(under, std::move(d));
    }
    const bool read = load_dir(root, under.empty() ? std::string() : under + "/", true, found);
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [k, e] : found) {
        e.order = g_card.next_order++;
        g_card.entries[k] = std::move(e);
    }
    return read;
}

// orig: (host) a sceMcStDateTime (the card keeps Japan's time: the host's own)
void date(uint32_t a, std::time_t t) {
    std::tm tm{};
    rac::platform::local_time(t, &tm);
    ee_write<uint8_t>(a, 0);
    ee_write<uint8_t>(a + 1, static_cast<uint8_t>(tm.tm_sec));
    ee_write<uint8_t>(a + 2, static_cast<uint8_t>(tm.tm_min));
    ee_write<uint8_t>(a + 3, static_cast<uint8_t>(tm.tm_hour));
    ee_write<uint8_t>(a + 4, static_cast<uint8_t>(tm.tm_mday));
    ee_write<uint8_t>(a + 5, static_cast<uint8_t>(tm.tm_mon + 1));
    ee_write<uint16_t>(a + 6, static_cast<uint16_t>(tm.tm_year + 1900));
}

// orig: (host) '*' / '?' patterns
bool wild(const char* p, const char* s) {
    if (*p == 0) return *s == 0;
    if (*p == '*') return wild(p + 1, s) || (*s != 0 && wild(p, s + 1));
    if (*s == 0) return false;
    return (*p == '?' || *p == *s) && wild(p + 1, s + 1);
}

// orig: (host) a command accepted: its number and result kept for sceMcSync; -200 when one is pending
int32_t post(int32_t cmd, int32_t result) {
    if (g_mc.on) return BUSY;
    trace(0x100 + static_cast<uint32_t>(cmd), static_cast<uint32_t>(result));
    g_mc.on = true;
    g_mc.cmd = cmd;
    g_mc.result = result;
    return 0;
}

// orig: (host) the card's state for a call on (port, slot): 0 usable, else the error to answer
int32_t card_state(int32_t port, int32_t slot) {
    if (port != 0 || slot != 0 || !g_card.present) return NO_CARD;
    if (!g_card.formatted) return UNFORMATTED;
    return 0;
}

// orig: (host)
OpenFile* file_of(int32_t fd) {
    if (fd < 0 || fd >= MAX_FDS || !g_card.fds[fd].used) return nullptr;
    return &g_card.fds[fd];
}

// orig: (host)
int32_t do_open(int32_t port, int32_t slot, const std::string& name, int32_t mode) {
    if (const int32_t s = card_state(port, slot); s != 0) return s;
    std::string p;
    if (!resolve(name, p) || p.empty()) return NOT_FOUND;
    if (!dir_exists(parent_of(p))) return NOT_FOUND;
    auto it = g_card.entries.find(p);
    if ((mode & 0x40) != 0) {  // a directory made
        if (it != g_card.entries.end()) return NOT_FOUND;
        if (!dir_read(parent_of(p))) return DENIED;
        if (used_clusters() + 1 > CLUSTERS) return NO_ROOM;
        Entry e;
        e.dir = true;
        e.order = g_card.next_order++;
        e.created = e.modified = std::time(nullptr);
        g_card.entries[p] = e;
        if (!host_mkdir(p)) {
            g_card.entries.erase(p);
            return DENIED;
        }
        return 0;
    }
    bool kept = false;
    if (it == g_card.entries.end()) {
        if ((mode & 0x200) == 0) return NOT_FOUND;
        if (!dir_read(parent_of(p))) return DENIED;
        Entry e;
        e.order = g_card.next_order++;
        e.created = e.modified = std::time(nullptr);
        it = g_card.entries.emplace(p, e).first;
        if (!host_write(p)) {
            g_card.entries.erase(it);
            return DENIED;
        }
    } else if (it->second.dir) {
        return DENIED;
    } else {
        const bool read = readable(p, it->second);  // (still not: opened, as an empty file; mc_write refuses it)
        // (the save data made again over a file that holds a save: no more than 8 bytes, its two sizes, is none)
        kept = read && (mode & 0x202) == 0x202 && !g_card.host.empty() && !shown_path(p) && it->second.data.size() > 8 && keep_saves();
    }
    for (int32_t fd = 0; fd < MAX_FDS; ++fd) {
        if (g_card.fds[fd].used) continue;
        g_card.fds[fd] = OpenFile{};
        g_card.fds[fd].used = true;
        g_card.fds[fd].path = p;
        g_card.fds[fd].mode = mode;
        g_card.fds[fd].kept = kept;
        if (log_on()) std::fprintf(stderr, "[memcard] open %s mode 0x%x: %zu bytes\n", p.c_str(), static_cast<unsigned>(mode), g_card.entries[p].data.size());
        return fd;
    }
    return TOO_MANY;
}

// orig: (host) a copy of a file the game is about to make again, beside the card and never in it (the games look through their
// card): <card>-backup/<folder>-cut/<file>, with a number when that name is taken. False when it could not be made
bool put_aside(const std::string& p) {
    fs::path dir = fs::path(g_card.host);
    if (!dir.has_filename()) dir = dir.parent_path();  // ("card/")
    dir += "-backup";
    dir /= parent_of(p) + "-cut";
    const fs::path file = fs::path(p).filename();
    const std::vector<uint8_t>& d = g_card.entries[p].data;
    std::error_code ec;
    fs::create_directories(dir, ec);
    for (int i = 1; i < 1000; ++i) {
        fs::path to = dir / file;
        if (i != 1) to.replace_filename(file.stem().string() + "-" + std::to_string(i) + file.extension().string());
        if (fs::exists(to, ec) || ec) continue;
        if (!rac::platform::write_file_replace(to, d.data(), d.size())) break;
        std::fprintf(stderr, "[memcard] %s is cut short (%zu bytes): made again, the old one is %s\n", p.c_str(), d.size(), to.string().c_str());
        return true;
    }
    std::fprintf(stderr, "[memcard] %s is cut short and cannot be copied to %s: it is left as it is\n", p.c_str(), dir.string().c_str());
    return false;
}

// orig: (host) see mc_card_on_save
bool is_save(const std::string& p) {
    const size_t at = p.rfind('/') + 1;  // (no folder: 0)
    const size_t n = p.size() - at;
    return at != 0 && n > 8 && p.compare(at, 4, "save") == 0 && p.compare(p.size() - 4, 4, ".bin") == 0 &&
           p.find_first_not_of("0123456789", at + 4) == p.size() - 4;
}
void tell_save(SaveEvent what, const std::string& p) {
    if (g_on_save && !g_card.host.empty() && !shown_path(p) && is_save(p)) g_on_save(what, p, host_path(p));
}
void tell_closed(const OpenFile& f) {
    if (f.wrote || f.failed) {
        if (!f.failed) tell_save(SaveEvent::kWritten, f.path);
        return;
    }
    const auto it = g_card.entries.find(f.path);
    if (it == g_card.entries.end() || it->second.data.size() < 8) return;
    const std::vector<uint8_t>& d = it->second.data;  // (+0 the size of its first block, which starts at +8)
    const uint64_t first = d[0] | d[1] << 8 | d[2] << 16 | static_cast<uint64_t>(d[3]) << 24;
    if (f.read_to > 8 + first) tell_save(SaveEvent::kLoaded, f.path);
}
}  // namespace

// orig: (host) stands in for sceMcInit (the SIF client bound to mcserv)
int32_t mc_init() { return 0; }

// orig: (host) stands in for sceMcGetInfo (command 1): type / free / format are
// written as the reply's end function does (when their pointers are not 0)
int32_t mc_get_info(int32_t port, int32_t slot, uint32_t type, uint32_t free, uint32_t format) {
    if (g_mc.on) return BUSY;
    trace(1, static_cast<uint32_t>(port), static_cast<uint32_t>(slot), type, free ^ (format << 7));
    int32_t r = card_state(port, slot);
    const bool card = r != NO_CARD;
    if (card && r == 0 && !g_card.seen) r = CHANGED;
    if (card) g_card.seen = true;
    if (type != 0) ee_write<int32_t>(type, card ? 2 : 0);
    if (card && free != 0) ee_write<int32_t>(free, g_card.formatted ? CLUSTERS - used_clusters() : 0);
    if (card && format != 0) ee_write<int32_t>(format, g_card.formatted ? 1 : 0);
    return post(1, r);
}

// orig: (host) stands in for sceMcOpen (command 2)
int32_t mc_open(int32_t port, int32_t slot, uint32_t name, int32_t mode) {
    if (g_mc.on) return BUSY;
    if (name == 0 || ee_read<uint8_t>(name) == 0) return -210;  // (the call refused: no name)
    trace(2, static_cast<uint32_t>(port), static_cast<uint32_t>(slot), static_cast<uint32_t>(std::hash<std::string>()(ee_string(name))), static_cast<uint32_t>(mode));
    return post(2, do_open(port, slot, ee_string(name), mode));
}

// orig: (host) stands in for sceMcMkdir (sceMcOpen with mode 0x40, command 0xb)
int32_t mc_mkdir(int32_t port, int32_t slot, uint32_t name) {
    if (g_mc.on) return BUSY;
    if (name == 0 || ee_read<uint8_t>(name) == 0) return -210;
    trace(0xb, static_cast<uint32_t>(port), static_cast<uint32_t>(slot), static_cast<uint32_t>(std::hash<std::string>()(ee_string(name))));
    return post(0xb, do_open(port, slot, ee_string(name), 0x40));
}

// orig: (host) stands in for sceMcClose (command 3)
int32_t mc_close(int32_t fd) {
    if (g_mc.on) return BUSY;
    trace(3, static_cast<uint32_t>(fd));
    OpenFile* f = file_of(fd);
    if (f == nullptr) return post(3, g_card.present ? NOT_FOUND : NO_CARD);
    f->used = false;
    if (f->kept) std::fprintf(stderr, "[memcard] %s holds a save: it is kept, not made again\n", f->path.c_str());
    f->made.clear();
    tell_closed(*f);
    return post(3, 0);
}

// orig: (host) stands in for sceMcSeek (command 4)
int32_t mc_seek(int32_t fd, int32_t offset, int32_t origin) {
    if (g_mc.on) return BUSY;
    trace(4, static_cast<uint32_t>(fd), static_cast<uint32_t>(offset), static_cast<uint32_t>(origin));
    OpenFile* f = file_of(fd);
    if (f == nullptr) return post(4, g_card.present ? NOT_FOUND : NO_CARD);
    const int64_t size = static_cast<int64_t>(g_card.entries[f->path].data.size());
    int64_t base = origin == 1 ? f->pos : origin == 2 ? size : 0;
    const int64_t pos = std::max<int64_t>(0, base + offset);
    f->pos = static_cast<uint32_t>(pos);
    return post(4, static_cast<int32_t>(pos));
}

// orig: (host) stands in for sceMcRead (command 5): the data reaches EE memory before
// the command is seen finished, as the IOP's DMA does
int32_t mc_read(int32_t fd, uint32_t buf, int32_t size) {
    if (g_mc.on) return BUSY;
    trace(5, static_cast<uint32_t>(fd), buf, static_cast<uint32_t>(size));
    OpenFile* f = file_of(fd);
    if (f == nullptr) return post(5, g_card.present ? NOT_FOUND : NO_CARD);
    if ((f->mode & 1) == 0) return post(5, DENIED);
    const std::vector<uint8_t>& d = g_card.entries[f->path].data;
    const uint32_t n = size <= 0 || f->pos >= d.size() ? 0u : std::min<uint32_t>(static_cast<uint32_t>(size), static_cast<uint32_t>(d.size()) - f->pos);
    for (uint32_t i = 0; i < n; ++i) ee_write<uint8_t>(buf + i, d[f->pos + i]);
    f->pos += n;
    if (n != 0) f->read_to = std::max(f->read_to, f->pos);
    return post(5, static_cast<int32_t>(n));
}

// orig: (host) stands in for sceMcWrite (command 6)
int32_t mc_write(int32_t fd, uint32_t buf, int32_t size) {
    if (g_mc.on) return BUSY;
    trace(6, static_cast<uint32_t>(fd), buf, static_cast<uint32_t>(size));
    OpenFile* f = file_of(fd);
    if (f == nullptr) return post(6, g_card.present ? NOT_FOUND : NO_CARD);
    if ((f->mode & 2) == 0) return post(6, DENIED);
    Entry& e = g_card.entries[f->path];
    if (e.unread) return post(6, DENIED);
    const uint32_t n = size <= 0 ? 0u : static_cast<uint32_t>(size);
    if (log_on()) std::fprintf(stderr, "[memcard] write %s at %u: %u bytes%s\n", f->path.c_str(), f->pos, n, f->kept ? " (kept as it is)" : "");
    const size_t end = static_cast<size_t>(f->pos) + n;
    const bool again = f->kept && end > e.data.size();  // (the game makes it longer than it is: cut short, no save)
    if (f->kept) {
        if (f->made.size() < end) f->made.resize(end);
        for (uint32_t i = 0; i < n; ++i) f->made[f->pos + i] = ee_read<uint8_t>(buf + i);
        if (!again) {
            f->pos += n;
            return post(6, static_cast<int32_t>(n));
        }
        if (!put_aside(f->path)) {
            f->failed = true;
            return post(6, DENIED);
        }
        f->kept = false;
    }
    const Entry before = g_card.host.empty() ? Entry{} : e;  // (put back when the host cannot write the file)
    if (end > e.data.size()) {
        const int32_t grow = static_cast<int32_t>((end + 1023) / 1024 - (e.data.size() + 1023) / 1024);
        if (used_clusters() + grow > CLUSTERS) {
            f->failed = true;
            return post(6, NO_ROOM);
        }
        e.data.resize(end);
    }
    if (again) std::copy(f->made.begin(), f->made.end(), e.data.begin());  // (what was written before this, too)
    for (uint32_t i = 0; i < n; ++i) e.data[f->pos + i] = ee_read<uint8_t>(buf + i);
    if (g_trace != 0) {
        uint32_t h = 0x811c9dc5u;
        for (uint32_t i = 0; i < n; ++i) h = (h ^ e.data[f->pos + i]) * 0x01000193u;
        trace(0x60, h);
    }
    e.modified = std::time(nullptr);
    if (!host_write(f->path)) {
        // the card keeps what the host's file still holds, and the game hears of a failed write (not "saved")
        e = before;
        f->failed = true;
        return post(6, DENIED);
    }
    f->wrote = f->wrote || n != 0;
    f->pos += n;
    return post(6, static_cast<int32_t>(n));
}

// orig: (host) stands in for sceMcGetDir (command 0xd)
int32_t mc_get_dir(int32_t port, int32_t slot, uint32_t name, int32_t mode, int32_t max, uint32_t table) {
    if (g_mc.on) return BUSY;
    if (name == 0 || ee_read<uint8_t>(name) == 0) return -210;
    trace(0xd, static_cast<uint32_t>(port), static_cast<uint32_t>(std::hash<std::string>()(ee_string(name))), static_cast<uint32_t>(mode), static_cast<uint32_t>(max) ^ (table << 8));
    if (const int32_t s = card_state(port, slot); s != 0) return post(0xd, s);
    if (mode == 0) {
        g_card.listing.clear();
        g_card.listed = 0;
        const std::string pat = ee_string(name);
        const size_t k = pat.rfind('/');
        std::string dir;
        if (!resolve(k == std::string::npos ? std::string() : pat.substr(0, k + 1), dir) || !dir_exists(dir)) return post(0xd, NOT_FOUND);
        const std::string leaf = k == std::string::npos ? pat : pat.substr(k + 1);
#if RAC_KNOB_MEMCARD_DOTS
        // a directory's first two entries on a PS2 card, "." and "..", listed as its files are (the game's
        // check of its save directory counts them: 8 files and these 2)
        for (const char* d : {".", ".."})
            if (wild(leaf.c_str(), d)) g_card.listing.push_back(dir.empty() ? std::string(d) : dir + "/" + d);
#endif
        std::vector<std::pair<uint64_t, std::string>> m;
        for (const auto& [p, e] : g_card.entries)
            if (parent_of(p) == dir && wild(leaf.c_str(), p.substr(dir.empty() ? 0 : dir.size() + 1).c_str())) m.emplace_back(e.order, p);
        std::sort(m.begin(), m.end());
        for (const auto& [o, p] : m) g_card.listing.push_back(p);
    }
    int32_t n = 0;
    while (n < max && g_card.listed < g_card.listing.size()) {
        const std::string p = g_card.listing[g_card.listed++];
        const std::string leaf = p.substr(p.rfind('/') == std::string::npos ? 0 : p.rfind('/') + 1);
        const bool dot = leaf == "." || leaf == "..";
        const auto it = g_card.entries.find(dot ? parent_of(p) : p);
        if (!dot && it == g_card.entries.end()) continue;
        const uint32_t t = table + static_cast<uint32_t>(n) * 0x40;
        for (uint32_t i = 0; i < 0x40; i += 4) ee_write<uint32_t>(t + i, 0);
        if (dot) {
            // the directory's own times (the root's: none), size 0; ".." hidden (0x2000), not readable
            if (it != g_card.entries.end()) {
                date(t, it->second.created);
                date(t + 8, it->second.modified);
            }
            ee_write<uint16_t>(t + 0x14, leaf == "." ? 0x8427 : 0xa426);
        } else {
            date(t, it->second.created);
            date(t + 8, it->second.modified);
            ee_write<uint32_t>(t + 0x10, static_cast<uint32_t>(it->second.size()));
            ee_write<uint16_t>(t + 0x14, it->second.dir ? 0x8427 : 0x8497);
        }
        for (size_t i = 0; i < leaf.size() && i < 31; ++i) ee_write<uint8_t>(t + 0x20 + static_cast<uint32_t>(i), static_cast<uint8_t>(leaf[i]));
        ++n;
    }
    return post(0xd, n);
}

// orig: (host) sceMcChdir (command 0xc; not in this build of libmc): the current directory kept
// (its old value to `cur` when not 0)
int32_t mc_chdir(int32_t port, int32_t slot, uint32_t dir, uint32_t cur) {
    if (g_mc.on) return BUSY;
    trace(0xc, static_cast<uint32_t>(port), static_cast<uint32_t>(slot), static_cast<uint32_t>(std::hash<std::string>()(ee_string(dir))), cur);
    if (const int32_t s = card_state(port, slot); s != 0) return post(0xc, s);
    if (cur != 0) {
        const std::string c = "/" + g_card.cwd;
        for (size_t i = 0; i <= c.size() && i < 0x3ff; ++i) ee_write<uint8_t>(cur + static_cast<uint32_t>(i), i < c.size() ? static_cast<uint8_t>(c[i]) : 0);
    }
    std::string p;
    if (dir == 0 || !resolve(ee_string(dir), p) || !dir_exists(p)) return post(0xc, NOT_FOUND);
    g_card.cwd = p;
    return post(0xc, 0);
}

// orig: (host) stands in for sceMcFormat (command 0x10): the card emptied
int32_t mc_format(int32_t port, int32_t slot) {
    if (g_mc.on) return BUSY;
    trace(0x10, static_cast<uint32_t>(port), static_cast<uint32_t>(slot));
    if (port != 0 || slot != 0 || !g_card.present) return post(0x10, NO_CARD);
    std::map<std::string, Entry> kept;  // (still on the host: still on the card)
    for (auto it = g_card.entries.rbegin(); it != g_card.entries.rend(); ++it) {
        if (it->second.unread || !host_remove(it->first)) kept.insert(*it);
        else if (!it->second.dir) tell_save(SaveEvent::kDeleted, it->first);
    }
    g_card.entries = std::move(kept);
    g_card.cwd.clear();
    g_card.formatted = true;
    for (OpenFile& f : g_card.fds) f.used = false;
    return post(0x10, g_card.entries.empty() ? 0 : DENIED);
}

// orig: (host) stands in for sceMcDelete (command 0xf)
int32_t mc_delete(int32_t port, int32_t slot, uint32_t name) {
    if (g_mc.on) return BUSY;
    if (name == 0 || ee_read<uint8_t>(name) == 0) return -210;
    trace(0xf, static_cast<uint32_t>(port), static_cast<uint32_t>(slot), static_cast<uint32_t>(std::hash<std::string>()(ee_string(name))));
    if (const int32_t s = card_state(port, slot); s != 0) return post(0xf, s);
    std::string p;
    if (!resolve(ee_string(name), p) || p.empty()) return post(0xf, NOT_FOUND);
    const auto it = g_card.entries.find(p);
    if (it == g_card.entries.end()) return post(0xf, NOT_FOUND);
    if (it->second.dir)
        for (const auto& [k, e] : g_card.entries)
            if (parent_of(k) == p) return post(0xf, NOT_EMPTY);
    for (const OpenFile& f : g_card.fds)
        if (f.used && f.path == p) return post(0xf, DENIED);
    if (it->second.unread) return post(0xf, DENIED);
    if (!host_remove(p)) return post(0xf, DENIED);  // (still on the host: still on the card)
    g_card.entries.erase(it);
    tell_save(SaveEvent::kDeleted, p);
    return post(0xf, 0);
}

// orig: (host) stands in for sceMcUnformat (command 0x11): the card unformatted (in
// memory: the host's directory keeps its files)
int32_t mc_unformat(int32_t port, int32_t slot) {
    if (g_mc.on) return BUSY;
    trace(0x11, static_cast<uint32_t>(port), static_cast<uint32_t>(slot));
    if (port != 0 || slot != 0 || !g_card.present) return post(0x11, NO_CARD);
    g_card.formatted = false;
    return post(0x11, 0);
}

// orig: (host) stands in for sceMcSync (): the command done at once
int32_t mc_sync(int32_t mode, uint32_t cmd, uint32_t result) {
    (void)mode;
    if (!g_mc.on) return -1;
    if (cmd != 0) ee_write<int32_t>(cmd, g_mc.cmd);
    if (result != 0) ee_write<int32_t>(result, g_mc.result);
    g_mc.on = false;
    return 1;
}

// orig: (host)
void mc_card_insert(const std::string& dir) {
    g_card = Card{};
    g_card.present = true;
    g_card.host = dir;
    if (!dir.empty()) {
        std::error_code ec;
        fs::create_directories(dir, ec);
        g_card.unread = !host_load(dir);
        if (g_card.unread) std::fprintf(stderr, "[memcard] cannot read %s\n", dir.c_str());
    }
}

// orig: (host) see memcard.h
bool mc_card_show_folder(const std::string& host_folder, const std::string& name) {
    std::error_code ec;
    if (!g_card.present || name.empty() || name.find('/') != std::string::npos || g_card.entries.count(name) != 0 ||
        !fs::is_directory(host_folder, ec))
        return false;
    (void)host_load(host_folder, name);
    g_card.shown.push_back(name);
    return true;
}

// orig: (host) see memcard.h
bool mc_card_show_files(const std::string& name, const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files) {
    if (!g_card.present || files.empty() || name.empty() || name.find('/') != std::string::npos || g_card.entries.count(name) != 0) return false;
    const auto add = [](const std::string& path, bool dir, const std::vector<uint8_t>& data) {
        Entry e;
        e.dir = dir;
        e.data = data;
        e.order = g_card.next_order++;
        e.created = e.modified = std::time(nullptr);
        g_card.entries[path] = std::move(e);
    };
    add(name, true, {});
    for (const auto& [file, data] : files) add(name + "/" + file, false, data);
    g_card.shown.push_back(name);
    return true;
}

// orig: (host)
void mc_card_remove() { g_card = Card{}; }

// orig: (host)
void mc_card_keep_saves(bool on) { g_keep = on; }

// orig: (host)
bool mc_card_present() { return g_card.present; }

// orig: (host)
std::string mc_default_card_dir() {
    if (const char* d = std::getenv(RAC_ENV("MEMCARD_DIR")); d != nullptr && *d != 0) return d;
    // ($XDG_DATA_HOME/<app>, else ~/.local/share/<app>; %APPDATA%\<app> on Windows)
    if (const std::filesystem::path d = rac::platform::data_dir(); !d.empty()) return (d / "memcard").string();
    return "memcard";
}

// orig: (host) testing
void mc_reset() {
    g_mc = Pending{};
    g_card = Card{};
}

// orig: (host) testing
void mc_snapshot_take() {
    g_snap_card = g_card;
    g_snap_mc = g_mc;
}

// orig: (host) testing
void mc_snapshot_restore() {
    g_card = g_snap_card;
    g_mc = g_snap_mc;
}

// orig: (host) testing
void mc_set_trace(uint32_t ee_word) { g_trace = ee_word; }

// orig: (host) testing: a card in memory with a file (its directories made)
void mc_card_put(const std::string& path, const std::vector<uint8_t>& data) {
    std::string p;
    if (!resolve("/" + path, p) || p.empty()) return;
    for (size_t k = p.find('/'); k != std::string::npos; k = p.find('/', k + 1)) {
        Entry& d = g_card.entries[p.substr(0, k)];
        if (d.order == 0) d.order = g_card.next_order++;
        d.dir = true;
    }
    Entry& e = g_card.entries[p];
    if (e.order == 0) e.order = g_card.next_order++;
    e.dir = false;
    e.data = data;
}

// orig: (host) testing: a card file's data (empty when none)
std::vector<uint8_t> mc_card_get(const std::string& path) {
    const auto it = g_card.entries.find(path);
    return it == g_card.entries.end() ? std::vector<uint8_t>() : it->second.data;
}

// orig: (host) a file of the host's own on the card (not through the game's commands)
bool mc_card_file_write(const std::string& path, const std::vector<uint8_t>& data) {
    if (!g_card.present || !g_card.formatted) return false;
    std::string p;
    if (!resolve("/" + path, p) || p.empty() || !dir_exists(parent_of(p))) return false;
    const bool existed = g_card.entries.count(p) != 0;
    if (!existed && !dir_read(parent_of(p))) return false;
    Entry& e = g_card.entries[p];
    if (e.dir || !readable(p, e)) return false;
    const Entry before = e;  // (put back when the host cannot write the file)
    if (e.order == 0) {
        e.order = g_card.next_order++;
        e.created = std::time(nullptr);
    }
    e.modified = std::time(nullptr);
    e.data = data;
    if (host_write(p)) return true;
    if (existed) e = before;
    else g_card.entries.erase(p);
    return false;
}

// orig: (host)
bool mc_card_file_read(const std::string& path, std::vector<uint8_t>& out) {
    if (!g_card.present) return false;
    std::string p;
    if (!resolve("/" + path, p)) return false;
    const auto it = g_card.entries.find(p);
    if (it == g_card.entries.end() || it->second.dir || !readable(p, it->second)) return false;
    out = it->second.data;
    return true;
}

// orig: (host)
void mc_card_on_save(std::function<void(SaveEvent, const std::string&, const fs::path&)> told) { g_on_save = std::move(told); }

// orig: (host) testing
void mc_set_pending(bool on, int32_t cmd, int32_t result) {
    g_mc.on = on;
    g_mc.cmd = cmd;
    g_mc.result = result;
}

}  // namespace RAC_PS2_NS

// The asset pack (see asset_pack.h).
#include <rac/content/asset_pack.h>

#include <rac/content/cook.h>
#include <rac/platform/platform.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <system_error>

namespace rac::content {

namespace fs = std::filesystem;

namespace {

constexpr char kMagic[8] = {'R', 'A', 'C', 'P', 'A', 'C', 'K', '1'};
constexpr std::size_t kHeader = 64, kEntry = 40;  // an entry: name u32, its length u32, size u64, id 2 x u64, first use u32, uses u32
// A piece: 1024 bytes on average. Smaller ones find little more and cost a table of their own size
constexpr std::size_t kLeast = 256, kMost = 4096;
constexpr int kBits = 10;

std::uint64_t mix(std::uint64_t x) {
    x = (x ^ x >> 30) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ x >> 27) * 0x94d049bb133111ebull;
    return x ^ x >> 31;
}
// (what each byte adds to the rolling hash: a file's pieces depend on it, a pack made before is still read)
constexpr std::size_t kBytes = 256;
const std::array<std::uint64_t, kBytes>& gear() {
    static const std::array<std::uint64_t, kBytes> g = [] {
        std::array<std::uint64_t, kBytes> t{};
        for (std::size_t i = 0; i < kBytes; ++i) t[i] = mix(i + 0x9e3779b97f4a7c15ull * (i + 1));
        return t;
    }();
    return g;
}
std::size_t piece_end(const std::uint8_t* d, std::size_t at, std::size_t size) {
    const std::array<std::uint64_t, kBytes>& g = gear();
    const std::size_t end = std::min(size, at + kMost);
    std::uint64_t h = 0;
    for (std::size_t i = at; i < end;) {
        h = (h << 1) + g[d[i++]];
        if (i - at >= kLeast && (h >> (64 - kBits)) == 0) return i;
    }
    return end;
}

template <class T> T get(const std::uint8_t* p) {
    T v = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) v = static_cast<T>(v | static_cast<T>(p[i]) << (8 * i));
    return v;
}
template <class T> void put(std::vector<std::uint8_t>& out, T v) {
    for (std::size_t i = 0; i < sizeof(T); ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

bool seek_to(std::FILE* f, std::uint64_t at) {
#if defined(_WIN32)
    return _fseeki64(f, static_cast<long long>(at), SEEK_SET) == 0;
#else
    return fseeko(f, static_cast<off_t>(at), SEEK_SET) == 0;
#endif
}

bool good_name(const std::string& n) {
    if (n.empty() || n.front() == '/' || n.back() == '/' || n.find('\\') != std::string::npos || n.find('\0') != std::string::npos) return false;
    for (std::size_t i = 0; i <= n.size();) {
        const std::size_t j = std::min(n.find('/', i), n.size());
        const std::string_view part(n.data() + i, j - i);
        if (part.empty() || part == "." || part == "..") return false;
        i = j + 1;
    }
    return true;
}

}  // namespace

ContentId content_id(const std::uint8_t* data, std::size_t size) {
    ContentId c{0x243f6a8885a308d3ull ^ size, 0x13198a2e03707344ull + size};
    const auto step = [&](std::uint64_t w) {
        c.a = std::rotl(c.a ^ mix(w + 0x9e3779b97f4a7c15ull), 27) * 0x9fb21c651e98df25ull;
        c.b = std::rotl(c.b + (w ^ c.a) * 0xc2b2ae3d27d4eb4full, 31) * 0x165667b19e3779f9ull;
    };
    std::size_t i = 0;
    for (; i + 8 <= size; i += 8) step(get<std::uint64_t>(data + i));
    std::uint64_t last = 0;
    for (std::size_t k = 0; i + k < size; ++k) last |= std::uint64_t{data[i + k]} << (8 * k);
    step(last);
    return {mix(c.a ^ c.b >> 1), mix(c.b + c.a)};
}

AssetPackWriter::~AssetPackWriter() {
    if (temporary_.empty()) return;
    out_.close();
    std::error_code ec;
    fs::remove(temporary_, ec);
}

bool AssetPackWriter::open(const fs::path& file, std::string& error) {
    if (!temporary_.empty()) return error = "the pack is already open", false;
    file_ = file;
    fs::path beside = file;
    beside += ".tmp";
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    out_.open(beside, std::ios::binary | std::ios::trunc);
    if (!out_) return error = "cannot write " + beside.string(), false;
    temporary_ = beside;
    const char none[kHeader] = {};  // (its place: finish() writes it)
    out_.write(none, sizeof none);
    starts_ = {0};
    return true;
}

bool AssetPackWriter::add(const std::string& name, const std::uint8_t* data, std::size_t size, std::string& error) {
    if (temporary_.empty()) return error = "the pack is not open", false;
    if (!good_name(name)) return error = "not a name for a pack: " + name, false;
    if (!names_.emplace(name, true).second) return error = name + " is in the pack already", false;
    Entry e{name, size, content_id(data, size), static_cast<std::uint32_t>(pieces_.size()), 0};
    for (std::size_t at = 0; at < size;) {
        const std::size_t end = piece_end(data, at, size);
        const auto [it, is_new] = seen_.try_emplace(content_id(data + at, end - at), static_cast<std::uint32_t>(starts_.size() - 1));
        if (is_new) {
            out_.write(reinterpret_cast<const char*>(data + at), static_cast<std::streamsize>(end - at));
            starts_.push_back(starts_.back() + (end - at));
        }
        pieces_.push_back(it->second);
        at = end;
    }
    if (pieces_.size() >= std::numeric_limits<std::uint32_t>::max()) return error = "too much for one pack", false;
    e.count = static_cast<std::uint32_t>(pieces_.size()) - e.first;
    given_ += size;
    entries_.push_back(std::move(e));
    if (!out_) return error = "cannot write " + temporary_.string() + " (is the disk full?)", false;
    return true;
}

bool AssetPackWriter::finish(std::string& error) {
    if (temporary_.empty()) return error = "the pack is not open", false;
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    std::vector<std::uint8_t> tables;
    std::string names;
    for (const Entry& e : entries_) {
        put(tables, static_cast<std::uint32_t>(names.size())), put(tables, static_cast<std::uint32_t>(e.name.size()));
        put(tables, e.size), put(tables, e.id.a), put(tables, e.id.b), put(tables, e.first), put(tables, e.count);
        names += e.name;
    }
    for (const std::uint32_t p : pieces_) put(tables, p);
    for (const std::uint64_t s : starts_) put(tables, s);
    tables.insert(tables.end(), names.begin(), names.end());
    const ContentId sum = content_id(tables.data(), tables.size());
    std::vector<std::uint8_t> header(kMagic, kMagic + sizeof kMagic);
    put(header, static_cast<std::uint32_t>(entries_.size())), put(header, static_cast<std::uint32_t>(starts_.size() - 1));
    put(header, static_cast<std::uint32_t>(pieces_.size())), put(header, static_cast<std::uint32_t>(names.size()));
    put(header, kHeader + starts_.back()), put(header, given_), put(header, sum.a), put(header, sum.b);
    header.resize(kHeader);
    out_.write(reinterpret_cast<const char*>(tables.data()), static_cast<std::streamsize>(tables.size()));
    out_.seekp(0);
    out_.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    out_.close();
    if (!out_) return error = "cannot write " + temporary_.string() + " (is the disk full?)", false;
    std::error_code ec;
    fs::rename(temporary_, file_, ec);
    if (ec) return error = "cannot put " + file_.string() + " in its place: " + ec.message(), false;
    temporary_.clear();
    return true;
}

AssetPack::~AssetPack() { close(); }
void AssetPack::close() {
    if (file_ != nullptr) std::fclose(file_);
    else if (data_ != nullptr) platform::unmap_file(reinterpret_cast<const std::byte*>(data_), bytes_);
    file_ = nullptr, tables_ = {};
    data_ = nullptr, bytes_ = files_ = pieces_ = 0;
}

// The header and the tables, one after the other, in tables_ (bytes_: the file's own)
bool AssetPack::open_by_parts(const fs::path& file) {
    std::error_code ec;
    const std::uint64_t bytes = fs::file_size(file, ec);
    if (ec || bytes < kHeader) return false;
#if defined(_WIN32)
    file_ = _wfopen(file.c_str(), L"rb");
#else
    file_ = std::fopen(file.c_str(), "rb");
#endif
    if (file_ == nullptr) return false;
    tables_.resize(kHeader);
    if (std::fread(tables_.data(), 1, kHeader, file_) == kHeader) {
        const std::uint64_t at = get<std::uint64_t>(tables_.data() + 24);
        if (at >= kHeader && at <= bytes) {
            const std::size_t n = static_cast<std::size_t>(bytes - at);
            tables_.resize(kHeader + n);
            if (seek_to(file_, at) && std::fread(tables_.data() + kHeader, 1, n, file_) == n) {
                data_ = tables_.data(), bytes_ = static_cast<std::size_t>(bytes);
                return true;
            }
        }
    }
    close();
    return false;
}

bool AssetPack::open(const fs::path& file, std::string& error) {
    close();
    const std::byte* mapped = nullptr;
    std::size_t bytes = 0;
    if (platform::map_file(file, &mapped, &bytes)) data_ = reinterpret_cast<const std::uint8_t*>(mapped), bytes_ = bytes;
    else if (!open_by_parts(file)) return error = "cannot read " + file.string(), false;
    bytes = bytes_;
    const auto bad = [&](const char* why) {
        error = file.string() + " is not a whole pack: " + why;
        close();
        return false;
    };
    if (bytes < kHeader || std::memcmp(data_, kMagic, sizeof kMagic) != 0) return bad("its header");
    const std::uint64_t files = get<std::uint32_t>(data_ + 8), pieces = get<std::uint32_t>(data_ + 12), uses = get<std::uint32_t>(data_ + 16), names = get<std::uint32_t>(data_ + 20);
    const std::uint64_t tables = get<std::uint64_t>(data_ + 24);
    const std::uint64_t size = files * kEntry + uses * 4 + (pieces + 1) * 8 + names;  // (each count 32 bits: no overflow)
    if (tables < kHeader || tables > bytes || bytes - tables != size) return bad("its length");
    const std::size_t at = file_ != nullptr ? kHeader : static_cast<std::size_t>(tables);  // (where they are in data_)
    const ContentId sum = content_id(data_ + at, static_cast<std::size_t>(size));
    if (sum != ContentId{get<std::uint64_t>(data_ + 40), get<std::uint64_t>(data_ + 48)}) return bad("its tables");
    files_ = static_cast<std::size_t>(files), pieces_ = static_cast<std::size_t>(pieces);
    entries_at_ = at, uses_at_ = entries_at_ + files_ * kEntry;
    starts_at_ = uses_at_ + static_cast<std::size_t>(uses) * 4, names_at_ = starts_at_ + (pieces_ + 1) * 8;
    const auto start = [&](std::uint64_t p) { return get<std::uint64_t>(data_ + starts_at_ + static_cast<std::size_t>(p) * 8); };
    if (start(0) != 0 || start(pieces) != tables - kHeader) return bad("its pieces");
    for (std::uint64_t p = 0; p < pieces; ++p)
        if (start(p) >= start(p + 1)) return bad("its pieces");
    for (std::size_t i = 0; i < files_; ++i) {
        const std::uint8_t* e = data_ + entries_at_ + i * kEntry;
        if (std::uint64_t{get<std::uint32_t>(e)} + get<std::uint32_t>(e + 4) > names) return bad("a name");
        if (i != 0 && !(name(i - 1) < name(i))) return bad("its names' order");
        const std::uint64_t first = get<std::uint32_t>(e + 32), count = get<std::uint32_t>(e + 36);
        if (first + count > uses) return bad("a file's pieces");
        std::uint64_t n = 0;
        for (std::uint64_t k = first; k < first + count; ++k) {
            const std::uint32_t p = get<std::uint32_t>(data_ + uses_at_ + static_cast<std::size_t>(k) * 4);
            if (p >= pieces) return bad("a file's pieces");
            n += start(p + 1) - start(p);
        }
        if (n != get<std::uint64_t>(e + 8)) return bad("a file's size");
    }
    return true;
}

std::string_view AssetPack::name(std::size_t i) const {
    const std::uint8_t* e = data_ + entries_at_ + i * kEntry;
    return {reinterpret_cast<const char*>(data_ + names_at_ + get<std::uint32_t>(e)), get<std::uint32_t>(e + 4)};
}
std::uint64_t AssetPack::size(std::size_t i) const { return get<std::uint64_t>(data_ + entries_at_ + i * kEntry + 8); }
ContentId AssetPack::id(std::size_t i) const {
    const std::uint8_t* e = data_ + entries_at_ + i * kEntry;
    return {get<std::uint64_t>(e + 16), get<std::uint64_t>(e + 24)};
}

std::pair<std::size_t, std::size_t> AssetPack::under(std::string_view prefix) const {
    const auto first_not = [&](std::size_t from, auto before) {
        std::size_t lo = from, hi = files_;
        while (lo < hi) {
            const std::size_t mid = lo + (hi - lo) / 2;
            if (before(name(mid))) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    };
    const std::size_t first = first_not(0, [&](std::string_view n) { return n < prefix; });
    return {first, first_not(first, [&](std::string_view n) { return n.substr(0, prefix.size()) == prefix; }) - first};
}
std::size_t AssetPack::find(std::string_view wanted) const {
    const auto [first, count] = under(wanted);
    return count != 0 && name(first) == wanted ? first : kNone;
}

void AssetPack::read(std::size_t i, std::vector<std::uint8_t>& out) const {
    const std::uint8_t* e = data_ + entries_at_ + i * kEntry;
    out.resize(static_cast<std::size_t>(get<std::uint64_t>(e + 8)));
    const std::size_t first = get<std::uint32_t>(e + 32), count = get<std::uint32_t>(e + 36);
    const auto start = [&](std::uint32_t p) { return static_cast<std::size_t>(get<std::uint64_t>(data_ + starts_at_ + std::size_t{p} * 8)); };
    std::size_t at = 0;
    if (file_ != nullptr) {  // (the pieces that follow each other in one reading)
        const std::lock_guard<std::mutex> lock(file_lock_);
        for (std::size_t k = first; k < first + count;) {
            std::uint32_t p = get<std::uint32_t>(data_ + uses_at_ + k * 4);
            const std::size_t from = start(p);
            while (++k < first + count && get<std::uint32_t>(data_ + uses_at_ + k * 4) == p + 1) ++p;
            const std::size_t n = start(p + 1) - from;
            if (!seek_to(file_, kHeader + from) || std::fread(out.data() + at, 1, n, file_) != n) return out.clear();
            at += n;
        }
        return;
    }
    for (std::size_t k = first; k < first + count; ++k) {
        const std::uint32_t p = get<std::uint32_t>(data_ + uses_at_ + k * 4);
        const std::size_t from = start(p), n = start(p + 1) - from;
        std::memcpy(out.data() + at, data_ + kHeader + from, n);
        at += n;
    }
}
bool AssetPack::read(std::string_view wanted, std::vector<std::uint8_t>& out) const {
    const std::size_t i = is_open() ? find(wanted) : kNone;
    if (i == kNone) return false;
    read(i, out);
    return out.size() == size(i);
}

bool pack_folder(const fs::path& dir, const fs::path& file, PackedFolder& made, std::string& error) {
    made = {};
    const auto whole = [&](const fs::path& p, std::vector<std::uint8_t>& out) {
        std::ifstream in(p, std::ios::binary | std::ios::ate);
        const std::streamoff n = in ? static_cast<std::streamoff>(in.tellg()) : -1;
        if (n < 0) return false;
        out.resize(static_cast<std::size_t>(n));
        in.seekg(0);
        return n == 0 || static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), n));
    };
    fs::path fresh = file;
    fresh += ".new";
    struct Remove {  // (it is renamed when all went well)
        const fs::path& path;
        ~Remove() {
            std::error_code ec;
            fs::remove(path, ec);
        }
    } const remove{fresh};
    const FileList files = files_under(dir);
    if (files.empty()) return error = "no files in " + dir.string(), false;
    std::vector<std::uint8_t> bytes, back;
    {
        AssetPackWriter w;
        if (!w.open(fresh, error)) return false;
        for (const auto& [name, path] : files) {
            if (!whole(path, bytes)) return error = "cannot read " + path.string(), false;
            if (!w.add(name, bytes.data(), bytes.size(), error)) return false;
        }
        if (!w.finish(error)) return false;
        made = {files.size(), w.given(), w.written()};
    }
    {
        AssetPack p;
        if (!p.open(fresh, error)) return false;
        for (const auto& [name, path] : files)
            if (!whole(path, bytes) || !p.read(name, back) || bytes != back) return error = name + " does not come back from the pack as it was", false;
    }
    std::error_code ec;
    fs::rename(fresh, file, ec);
    if (ec) return error = "cannot put " + file.string() + " in its place: " + ec.message(), false;
    return true;
}

}  // namespace rac::content

// See kept.h.
#include <rac/kept/kept.h>

#include <rac/platform/platform.h>

#include <cstdio>
#include <cstring>
#include <system_error>

namespace rac::kept {

namespace {
constexpr size_t kMagic = 4, kHead = 8, kValueHead = 4, kMost = 0xffff;
constexpr size_t kBiggestFile = 1 << 20;  // (a file of ours is a few hundred bytes)

void put16(std::vector<uint8_t>& d, size_t v) {
    d.push_back(static_cast<uint8_t>(v & 0xff));
    d.push_back(static_cast<uint8_t>(v >> 8 & 0xff));
}
uint16_t get16(const std::vector<uint8_t>& d, size_t at) { return static_cast<uint16_t>(d[at] | d[at + 1] << 8); }

std::vector<uint8_t> read(const std::filesystem::path& path) {
    std::vector<uint8_t> d;
    std::FILE* f = rac::platform::open_file(path, "rb");
    if (f == nullptr) return d;
    uint8_t part[4096];
    for (size_t n; d.size() < kBiggestFile && (n = std::fread(part, 1, sizeof part, f)) != 0;) d.insert(d.end(), part, part + n);
    std::fclose(f);
    return d;
}
}  // namespace

std::vector<uint8_t> number(uint8_t v) { return {v}; }

std::vector<uint8_t> text(std::string_view s) { return {s.begin(), s.end()}; }

int number_of(const Values& v, uint16_t id, int count, int other) {
    const auto it = v.find(id);
    return it != v.end() && it->second.size() == 1 && it->second[0] < count ? it->second[0] : other;
}

std::string text_of(const Values& v, uint16_t id) {
    const auto it = v.find(id);
    return it == v.end() ? std::string() : std::string(it->second.begin(), it->second.end());
}

std::vector<uint8_t> to_bytes(const Values& v, std::string_view magic) {
    std::vector<uint8_t> d(magic.begin(), magic.end());
    d.resize(kMagic);
    put16(d, kVersion);
    put16(d, 0);
    size_t n = 0;
    for (const auto& [id, value] : v) {
        if (value.size() > kMost || n == kMost) continue;
        put16(d, id);
        put16(d, value.size());
        d.insert(d.end(), value.begin(), value.end());
        ++n;
    }
    d[6] = static_cast<uint8_t>(n & 0xff);
    d[7] = static_cast<uint8_t>(n >> 8);
    return d;
}

bool from_bytes(const std::vector<uint8_t>& d, std::string_view magic, Values& out) {
    out.clear();
    if (magic.size() != kMagic || d.size() < kHead || std::memcmp(d.data(), magic.data(), kMagic) != 0 || get16(d, 4) > kVersion) return false;
    size_t at = kHead;
    for (uint32_t left = get16(d, 6); left != 0 && d.size() - at >= kValueHead; --left) {
        const uint16_t id = get16(d, at);
        const size_t size = get16(d, at + 2);
        at += kValueHead;
        if (d.size() - at < size) break;
        out[id].assign(d.begin() + static_cast<std::ptrdiff_t>(at), d.begin() + static_cast<std::ptrdiff_t>(at + size));
        at += size;
    }
    return true;
}

std::filesystem::path beside(const std::filesystem::path& save) {
    const std::filesystem::path folder = save.parent_path();
    std::filesystem::path name = folder.filename();
    name += "-";
    name += save.stem();
    name += ".pc";
    return folder.parent_path().parent_path() / name;
}

void Kept::start(const Values& general) {
    std::lock_guard<std::mutex> lk(m_);
    general_ = now_ = seen_ = general;
    changed_ = false;
}

bool Kept::take(Values& now) {
    std::lock_guard<std::mutex> lk(m_);
    if (!changed_) return false;
    changed_ = false;
    now = seen_ = now_;
    return true;
}

void Kept::settle(const Values& held) {
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& [id, value] : held) {
        if (now_[id] == seen_[id]) now_[id] = value;  // (else another save came since)
        seen_[id] = value;
    }
}

void Kept::choose(const Values& now) {
    std::lock_guard<std::mutex> lk(m_);
    for (const auto& [id, value] : now) {  // (a save loaded since the last take is not undone: only what the player changed)
        const auto was = seen_.find(id);
        if (was != seen_.end() && was->second == value) continue;
        seen_[id] = now_[id] = general_[id] = value;
    }
}

Values Kept::general() const {
    std::lock_guard<std::mutex> lk(m_);
    return general_;
}

void Kept::loaded(const std::filesystem::path& save) {
    Values in;
    from_bytes(read(beside(save)), magic_, in);
    std::lock_guard<std::mutex> lk(m_);
    now_ = general_;
    for (auto& [id, value] : in)
        if (now_.count(id) != 0) now_[id] = std::move(value);  // (an id this build does not know: left)
    changed_ = true;
}

bool Kept::written(const std::filesystem::path& save) {
    std::vector<uint8_t> d;
    {
        std::lock_guard<std::mutex> lk(m_);
        d = to_bytes(now_, magic_);
    }
    const std::filesystem::path path = beside(save);
    if (rac::platform::write_file_replace(path, d.data(), d.size())) return true;
    deleted(save);
    std::fprintf(stderr, "[kept] cannot write %s: the save keeps no settings\n", path.string().c_str());
    return false;
}

void Kept::deleted(const std::filesystem::path& save) {
    std::error_code ec;
    std::filesystem::remove(beside(save), ec);
}

void Kept::fresh() {
    std::lock_guard<std::mutex> lk(m_);
    now_ = general_;
    changed_ = true;
}

}  // namespace rac::kept

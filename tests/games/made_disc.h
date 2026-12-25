#pragma once
// tests: a small PS2 disc image made in memory: an ISO 9660 tree of a root and one folder G/, SYSTEM.CNF, and bytes put at any sector
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace made {

using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t kSector = 2048;

inline void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    if (b.size() < at + 4) b.resize(at + 4);
    std::memcpy(&b[at], &v, 4);
}

class Disc {
public:
    Disc(const std::string& boot, const std::string& version) {
        const std::string cnf = "BOOT2 = cdrom0:\\" + boot + ";1\r\nVER = " + version + "\r\nVMODE = NTSC\r\n";
        im_.resize(24 * kSector);
        im_[16 * kSector] = 1;
        std::memcpy(&im_[16 * kSector + 1], "CD001", 5);
        record(16 * kSector + 156, 20, kSector, true, std::string(1, '\0'));
        root_ = 20 * kSector;
        root_ += record(root_, 20, kSector, true, std::string(1, '\0'));
        root_ += record(root_, 22, static_cast<std::uint32_t>(cnf.size()), false, "SYSTEM.CNF;1");
        root_ += record(root_, 21, kSector, true, "G");
        g_ = 21 * kSector;
        std::memcpy(&im_[22 * kSector], cnf.data(), cnf.size());
    }
    // `b` at sector `lba`
    void put(std::size_t lba, const Bytes& b) {
        if (im_.size() < lba * kSector + b.size()) im_.resize((lba + (b.size() + kSector - 1) / kSector) * kSector);
        std::memcpy(&im_[lba * kSector], b.data(), b.size());
    }
    // the same, as the file G/<name>
    void put_file(std::size_t lba, const Bytes& b, const std::string& name) {
        put(lba, b);
        g_ += record(g_, static_cast<std::uint32_t>(lba), static_cast<std::uint32_t>(b.size()), false, name + ";1");
    }
    Bytes& bytes() { return im_; }
    void save(const std::filesystem::path& path) const {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(im_.data()), static_cast<std::streamsize>(im_.size()));
    }

private:
    std::size_t record(std::size_t at, std::uint32_t lba, std::uint32_t size, bool dir, const std::string& name) {
        const std::size_t n = (33 + name.size() + 1) & ~std::size_t{1};
        im_[at] = static_cast<std::uint8_t>(n);
        put32(im_, at + 2, lba);
        put32(im_, at + 10, size);
        im_[at + 25] = dir ? 2 : 0;
        im_[at + 32] = static_cast<std::uint8_t>(name.size());
        std::memcpy(&im_[at + 33], name.data(), name.size());
        return n;
    }
    Bytes im_;
    std::size_t root_ = 0, g_ = 0;
};

}  // namespace made

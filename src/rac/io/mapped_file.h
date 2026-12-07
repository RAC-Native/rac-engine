#pragma once
// rac/io/mapped_file.h — a read-only memory-mapped file (rac/platform: mmap, MapViewOfFile).
// From src/io/mapped_file.h of rac1-native-game native/1.0 c49b96ba (main 4b03be95) and rac3-native-game 508d412: the same
// code apart from the namespace. Moved here in stage A1 (docs/DESIGN.md section 7).
// Read-only memory-mapped file. Used by tools that previously read the whole
// 4 GB ISO into a std::vector (needed > 4 GB RAM).

#include <cstddef>
#include <filesystem>
#include <span>

// (by its place beside this header, not <rac/platform/platform.h>: a game's unit without the engine's include path - one
// whose flags must stay as they are, docs/DESIGN.md section 4 - can reach this header by its path in the submodule)
#include "../platform/platform.h"

namespace rac::io {

class MappedFile {
public:
    MappedFile() = default;
    explicit MappedFile(const std::filesystem::path& path) { open(path); }
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    ~MappedFile() { close(); }

    bool open(const std::filesystem::path& path) {
        close();
        return platform::map_file(path, &data_, &size_);  // (mmap; MapViewOfFile on Windows)
    }

    void close() {
        if (data_) platform::unmap_file(data_, size_);
        data_ = nullptr;
        size_ = 0;
    }

    const std::byte* data() const { return data_; }
    std::size_t size() const { return size_; }
    std::span<const std::byte> span() const { return {data_, size_}; }
    explicit operator bool() const { return data_ != nullptr; }

private:
    const std::byte* data_ = nullptr;
    std::size_t size_ = 0;
};

}  // namespace rac::io

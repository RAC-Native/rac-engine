#pragma once
// rac/net/wire.h - the bytes of rac::net's packets (docs/online.md section 9.2). Header-only.
//
// Every number is little-endian; a varint is LEB128 (7 bits a byte, low first, at most 10 bytes for 64 bits). A Reader never
// reads past its end: a short or malformed input sets its failure flag, every later read returns 0 / empty, and the caller
// checks ok() once at the end. Nothing here allocates but the string / byte reads that return a container.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace rac::net {

class Writer {
public:
    explicit Writer(std::vector<uint8_t>& out) : out_(out) {}

    void u8(uint8_t v) { out_.push_back(v); }
    void u16(uint16_t v) { put_le(v, 2); }
    void u32(uint32_t v) { put_le(v, 4); }
    void u64(uint64_t v) { put_le(v, 8); }
    void varint(uint64_t v) {
        while (v >= 0x80) {
            out_.push_back(static_cast<uint8_t>(v | 0x80));
            v >>= 7;
        }
        out_.push_back(static_cast<uint8_t>(v));
    }
    void bytes(const void* data, size_t size) {
        const auto* p = static_cast<const uint8_t*>(data);
        out_.insert(out_.end(), p, p + size);
    }
    // a length (varint) and the bytes
    void blob(const void* data, size_t size) {
        varint(size);
        bytes(data, size);
    }
    void str(std::string_view s) { blob(s.data(), s.size()); }
    size_t size() const { return out_.size(); }

private:
    void put_le(uint64_t v, int n) {
        for (int i = 0; i < n; ++i) out_.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    std::vector<uint8_t>& out_;
};

class Reader {
public:
    Reader(const uint8_t* data, size_t size) : p_(data), end_(data + size) {}

    bool ok() const { return ok_; }
    size_t left() const { return ok_ ? static_cast<size_t>(end_ - p_) : 0; }
    const uint8_t* cursor() const { return p_; }

    uint8_t u8() { return static_cast<uint8_t>(get_le(1)); }
    uint16_t u16() { return static_cast<uint16_t>(get_le(2)); }
    uint32_t u32() { return static_cast<uint32_t>(get_le(4)); }
    uint64_t u64() { return get_le(8); }
    uint64_t varint() {
        uint64_t v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (!need(1)) return 0;
            const uint8_t b = *p_++;
            // the tenth byte may carry only the top bit of 64
            if (shift == 63 && (b & 0x7e) != 0) return fail();
            v |= static_cast<uint64_t>(b & 0x7f) << shift;
            if ((b & 0x80) == 0) return v;
        }
        return fail();
    }
    // a view of the next size bytes (nullptr on failure)
    const uint8_t* take(size_t size) {
        if (!need(size)) return nullptr;
        const uint8_t* at = p_;
        p_ += size;
        return at;
    }
    // a blob's length, checked against what is left and against max
    size_t blob_size(size_t max) {
        const uint64_t n = varint();
        if (!ok_ || n > max || n > left()) {
            fail();
            return 0;
        }
        return static_cast<size_t>(n);
    }
    std::string str(size_t max) {
        const size_t n = blob_size(max);
        const uint8_t* at = take(n);
        return at ? std::string(reinterpret_cast<const char*>(at), n) : std::string();
    }
    void skip(size_t size) { take(size); }

private:
    bool need(size_t n) {
        if (!ok_ || static_cast<size_t>(end_ - p_) < n) {
            fail();
            return false;
        }
        return true;
    }
    uint64_t get_le(int n) {
        if (!need(static_cast<size_t>(n))) return 0;
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v |= static_cast<uint64_t>(p_[i]) << (8 * i);
        p_ += n;
        return v;
    }
    uint64_t fail() {
        ok_ = false;
        p_ = end_;
        return 0;
    }
    const uint8_t* p_;
    const uint8_t* end_;
    bool ok_ = true;
};

// Sequence numbers of 16 bits that wrap: a is newer than b when it is ahead by less than half the space.
inline bool seq_newer(uint16_t a, uint16_t b) {
    return a != b && static_cast<uint16_t>(a - b) < 0x8000;
}

}  // namespace rac::net

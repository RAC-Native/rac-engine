// rac/net/wire.h: numbers and varints round-trip; malformed input fails the Reader and never reads past its end.
#include <rac/net/wire.h>

#include <limits>

#include "check.h"

using namespace rac::net;

int main() {
    {
        std::vector<uint8_t> buf;
        Writer w(buf);
        const uint64_t values[] = {0, 1, 127, 128, 300, 16383, 16384, 0xffffffffull, std::numeric_limits<uint64_t>::max()};
        for (uint64_t v : values) w.varint(v);
        w.u8(0xab);
        w.u16(0x1234);
        w.u32(0xdeadbeef);
        w.u64(0x0102030405060708ull);
        w.str("hello");
        Reader r(buf.data(), buf.size());
        for (uint64_t v : values) CHECK(r.varint() == v);
        CHECK(r.u8() == 0xab);
        CHECK(r.u16() == 0x1234);
        CHECK(r.u32() == 0xdeadbeef);
        CHECK(r.u64() == 0x0102030405060708ull);
        CHECK(r.str(16) == "hello");
        CHECK(r.ok());
        CHECK(r.left() == 0);
        // little-endian on the wire
        std::vector<uint8_t> le;
        Writer lw(le);
        lw.u32(0x11223344);
        CHECK(le.size() == 4 && le[0] == 0x44 && le[3] == 0x11);
        // the largest varint is 10 bytes
        std::vector<uint8_t> big;
        Writer bw(big);
        bw.varint(std::numeric_limits<uint64_t>::max());
        CHECK(big.size() == 10);
    }
    {  // truncated
        const uint8_t b[] = {0x01, 0x02, 0x03};
        Reader r(b, sizeof b);
        CHECK(r.u32() == 0);
        CHECK(!r.ok());
        CHECK(r.u8() == 0);  // (stays failed)
        CHECK(r.left() == 0);
    }
    {  // a varint that never ends
        const uint8_t b[] = {0x80, 0x80, 0x80};
        Reader r(b, sizeof b);
        r.varint();
        CHECK(!r.ok());
    }
    {  // a varint of 11 bytes, and one whose tenth byte overflows 64 bits
        uint8_t b[11];
        for (int i = 0; i < 10; ++i) b[i] = 0x80;
        b[10] = 0x01;
        Reader r(b, sizeof b);
        r.varint();
        CHECK(!r.ok());
        uint8_t c[10];
        for (int i = 0; i < 9; ++i) c[i] = 0xff;
        c[9] = 0x02;
        Reader rc(c, sizeof c);
        rc.varint();
        CHECK(!rc.ok());
    }
    {  // a string longer than allowed, and longer than the input
        std::vector<uint8_t> buf;
        Writer w(buf);
        w.str("abcdef");
        Reader r(buf.data(), buf.size());
        CHECK(r.str(5).empty());
        CHECK(!r.ok());
        const uint8_t lie[] = {0x7f, 'a'};
        Reader r2(lie, sizeof lie);
        CHECK(r2.str(1000).empty());
        CHECK(!r2.ok());
    }
    {  // sequence numbers wrap
        CHECK(seq_newer(1, 0));
        CHECK(!seq_newer(0, 1));
        CHECK(seq_newer(0, 65535));
        CHECK(!seq_newer(5, 5));
        CHECK(seq_newer(0x7fff, 0));
        CHECK(!seq_newer(0x8000, 0));
    }
    return finish("net_wire");
}

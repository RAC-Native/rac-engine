// rac/net/protocol.h: negotiation's rules, the Hello's encoding and limits, SipHash's reference vectors, addresses.
#include <rac/net/protocol.h>

#include "check.h"

using namespace rac::net;

namespace {
Hello hello(uint32_t game, std::vector<Capability> caps) {
    Hello h;
    h.game_id = game;
    h.build = "test";
    h.capabilities = std::move(caps);
    return h;
}
}  // namespace

int main() {
    {  // agreed: the common ids, the lower version, required if either requires; symmetric
        const Hello a = hello(3, {{"engine.lockstep", 2, false}, {"game.modes", 5, true}, {"only.a", 1, false}});
        const Hello b = hello(3, {{"game.modes", 3, false}, {"engine.lockstep", 4, false}, {"only.b", 1, false}});
        const Negotiation ab = negotiate(a, b), ba = negotiate(b, a);
        CHECK(ab.ok() && ba.ok());
        CHECK(ab.agreed.size() == 2);
        CHECK(ab.version_of("engine.lockstep") == 2);
        CHECK(ab.version_of("game.modes") == 3);
        CHECK(ab.version_of("only.a") == 0);
        CHECK(ab.agreed.size() == ba.agreed.size());
        for (size_t i = 0; i < ab.agreed.size() && i < ba.agreed.size(); ++i) {
            CHECK(ab.agreed[i].id == ba.agreed[i].id);
            CHECK(ab.agreed[i].version == ba.agreed[i].version);
            CHECK(ab.agreed[i].required == ba.agreed[i].required);
        }
        CHECK(ab.agreed[1].id == "game.modes" && ab.agreed[1].required);
    }
    {  // another game
        CHECK(negotiate(hello(3, {}), hello(4, {})).reason == Reason::kGame);
    }
    {  // a required capability missing, on either side: both name the same (the lowest) id
        const Hello a = hello(1, {{"sim:aaaa", 1, true}, {"z.mode", 1, true}});
        const Hello b = hello(1, {{"sim:bbbb", 1, true}});
        const Negotiation ab = negotiate(a, b), ba = negotiate(b, a);
        CHECK(ab.reason == Reason::kCapability && ba.reason == Reason::kCapability);
        CHECK(ab.detail == "sim:aaaa" && ba.detail == "sim:aaaa");
    }
    {  // the Hello's encoding round-trips; limits are refused
        const Hello a = hello(2, {{"x", 7, true}, {"y", 65535, false}});
        std::vector<uint8_t> buf;
        Writer w(buf);
        write_hello(w, a);
        Reader r(buf.data(), buf.size());
        Hello b;
        CHECK(read_hello(r, b));
        CHECK(b.game_id == 2 && b.build == "test" && b.capabilities.size() == 2);
        CHECK(b.capabilities[0].id == "x" && b.capabilities[0].version == 7 && b.capabilities[0].required);
        CHECK(b.capabilities[1].version == 65535 && !b.capabilities[1].required);
        std::vector<uint8_t> bad;
        Writer bw(bad);
        bw.u32(1);
        bw.str("b");
        bw.varint(kMaxCapabilities + 1);
        Reader br(bad.data(), bad.size());
        CHECK(!read_hello(br, b));
        for (size_t cut = 0; cut < buf.size(); ++cut) {  // every truncation fails
            Reader tr(buf.data(), cut);
            CHECK(!read_hello(tr, b));
        }
    }
    {  // SipHash-2-4: the reference vectors (key 00..0f, message 00..len-1)
        uint8_t key[16], msg[64];
        for (int i = 0; i < 16; ++i) key[i] = static_cast<uint8_t>(i);
        for (int i = 0; i < 64; ++i) msg[i] = static_cast<uint8_t>(i);
        CHECK(siphash24(key, msg, 0) == 0x726fdb47dd0e0e31ull);
        CHECK(siphash24(key, msg, 1) == 0x74f839c593dc67fdull);
        CHECK(siphash24(key, msg, 15) == 0xa129ca6149be45e5ull);
        CHECK(siphash24(key, msg, 63) == 0x958a324ceb064572ull);
        const Address a = Address::ipv4(10, 0, 0, 1, 5000), b = Address::ipv4(10, 0, 0, 2, 5000);
        CHECK(handshake_cookie(key, a, 1, 1) != handshake_cookie(key, b, 1, 1));
        CHECK(handshake_cookie(key, a, 1, 1) != handshake_cookie(key, a, 1, 2));
    }
    {  // addresses
        const Address a = Address::parse("192.168.1.20:7777");
        CHECK(a.family == Address::Family::kIpv4 && a.port == 7777 && a.bytes[0] == 192 && a.bytes[3] == 20);
        CHECK(a.to_string() == "192.168.1.20:7777");
        const Address b = Address::parse("[::1]:9");
        CHECK(b.family == Address::Family::kIpv6 && b.bytes[15] == 1 && b.port == 9);
        CHECK(b.to_string() == "[0:0:0:0:0:0:0:1]:9");
        const Address c = Address::parse("[2001:db8::7:1]:80");
        CHECK(c.valid() && c.bytes[0] == 0x20 && c.bytes[1] == 0x01 && c.bytes[13] == 7 && c.bytes[15] == 1);
        CHECK(Address::parse("loop:3") == Address::loopback(3));
        for (const char* bad : {"", "1.2.3:4", "1.2.3.4", "1.2.3.256:1", "1.2.3.4:65536", "[::1]", "[1:2:3:4:5:6:7:8:9]:1",
                                "[1::2::3]:1", "a.b.c.d:1", "1.2.3.4:x"})
            CHECK(!Address::parse(bad).valid());
        CHECK(Address::parse("1.2.3.4:5") == Address::ipv4(1, 2, 3, 4, 5));
        CHECK(Address::parse("1.2.3.4:5").hash() != Address::parse("1.2.3.4:6").hash());
    }
    return finish("net_protocol");
}

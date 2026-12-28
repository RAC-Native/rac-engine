// Whatever comes from the network, thrown at each of rac::net's readers: no crash, no read or write outside a buffer, and an
// honest machine's state still in its bounds. One source, two programs:
//   net_fuzz_readers [rounds] [seed]   made-up inputs from a seed, the same on every machine: a test like the others, best
//                                      with -DSANITIZE=ON. A failure prints its reader, round and seed, and writes the input
//                                      to fuzz-input.bin; `net_fuzz_readers <file>` runs one input again
//   net_libfuzzer [corpus] ...         clang's libFuzzer, for hours if wanted (-DFUZZ=ON with clang++)
// An input: a byte that picks the reader, then its data; the readers of messages take several, each its head and its bytes.
#include <rac/net/chat.h>
#include <rac/net/code.h>
#include <rac/net/directory.h>
#include <rac/net/json.h>
#include <rac/net/lockstep.h>
#include <rac/net/presence.h>
#include <rac/net/progress.h>
#include <rac/net/relay.h>
#include <rac/net/start_gate.h>
#include <rac/net/state_pack.h>
#include <rac/net/state_sync.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace rac::net;

namespace {

#define REQUIRE(cond)                                                                     \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: not so: %s\n", __FILE__, __LINE__, #cond);       \
            std::abort();                                                                 \
        }                                                                                 \
    } while (0)

constexpr uint64_t kStep = 16'667;
constexpr size_t kInputSize = 4, kSlots = 4;

// the input, taken apart; past its end: zeros
struct Input {
    const uint8_t* at;
    size_t left;
    uint8_t u8() { return left ? --left, *at++ : 0; }
    uint16_t u16() { return static_cast<uint16_t>(u8() | u8() << 8); }
    // a piece with its length before it, or what is left
    std::vector<uint8_t> piece() {
        const size_t n = std::min<size_t>(u16() % 1500, left);
        std::vector<uint8_t> out(at, at + n);
        at += n, left -= n;
        return out;
    }
};

EndpointConfig endpoint_config(uint64_t seed, bool listen) {
    EndpointConfig c;
    c.hello.game_id = 4;
    c.hello.build = "fuzz";
    c.hello.capabilities = {{kCapabilitySession, kSessionVersion, true}, {kCapabilityLockstep, 1, true},  {kCapabilityPresence, 1, true},
                            {kCapabilityProgress, 1, true},              {kCapabilityChat, 1, false},     {kCapabilityDropIn, 1, false}};
    c.seed = seed;
    c.listen = listen;
    c.discoverable = listen;
    return c;
}

// --- datagrams from anyone ---

// to a host and to a guest of its, from a stranger and from the guest's own address (whoever can write it on a datagram)
void datagrams(Input in) {
    struct Shared final : Transport {  // the guest's socket, used by the fuzzer too
        std::shared_ptr<Transport> inner;
        bool send(const Address& to, const uint8_t* d, size_t n) override { return inner->send(to, d, n); }
        int receive(Address& from, uint8_t* b, size_t n) override { return inner->receive(from, b, n); }
        Address local_address() const override { return inner->local_address(); }
    };
    LoopbackNetwork net(3);
    uint64_t now = 1'000'000;
    net.set_time(now);
    Endpoint host(net.create(), endpoint_config(1, true));
    auto socket = std::make_unique<Shared>();
    socket->inner = net.create();
    const std::shared_ptr<Transport> guests = socket->inner;
    Endpoint guest(std::move(socket), endpoint_config(2, false));
    auto stranger = net.create();
    const Address at_host = host.transport().local_address(), at_guest = guest.transport().local_address();
    guest.connect(at_host, now);
    Event e;
    const auto step = [&] {
        now += kStep;
        net.set_time(now);
        host.update(now);
        guest.update(now);
        while (host.poll(e)) {}
        while (guest.poll(e)) {}
    };
    for (int i = 0; i < 6; ++i) step();
    REQUIRE(host.peers().size() == 1);
    for (int n = 0; in.left && n < 64; ++n) {
        const uint8_t how = in.u8();
        std::vector<uint8_t> d = in.piece();
        if (!(how & 8) && d.size() >= 5) {  // (past the magic, a kind that exists)
            std::memcpy(d.data(), &kMagic, 4);
            d[4] = static_cast<uint8_t>(1 + d[4] % 10);
        }
        if (how & 16) d.resize(std::max(d.size(), kMinConnectSize));
        (how & 1 ? *guests : *stranger).send(how & 2 ? at_guest : at_host, d.data(), d.size());
        if (how & 4) step();
    }
    step();
    REQUIRE(host.peers().size() <= host.config().max_peers);
}

// to a relay, from three addresses, and from the relay to its clients
void relay(Input in) {
    LoopbackNetwork net(5);
    uint64_t now = 1'000'000;
    net.set_time(now);
    RelayConfig rc;
    rc.max_sessions = 4, rc.max_clients = 4, rc.seed = 6;
    auto wire = net.create();
    const Address at_relay = wire->local_address();
    RelayServer server(std::move(wire), rc);
    auto host = RelayTransport::host(net.create(), at_relay, 7);
    std::unique_ptr<RelayTransport> guest;
    std::unique_ptr<Transport> others[3] = {net.create(), net.create(), net.create()};
    Address from;
    uint8_t buf[2048];
    const auto step = [&] {
        now += kStep;
        net.set_time(now);
        server.update(now);
        for (RelayTransport* t : {host.get(), guest.get()}) {
            if (!t) continue;
            t->poll(now);
            while (t->receive(from, buf, sizeof buf) >= 0) {}
        }
    };
    for (int i = 0; i < 6; ++i) step();
    REQUIRE(host->ready());
    guest = RelayTransport::join(net.create(), at_relay, host->code(), 8);
    for (int i = 0; i < 6; ++i) step();
    REQUIRE(guest->ready() && server.clients() == 2);
    const Address at[] = {at_relay, host->local_address(), guest->local_address()};
    for (int n = 0; in.left && n < 64; ++n) {
        const uint8_t how = in.u8();
        std::vector<uint8_t> d = in.piece();
        if (!(how & 128) && d.size() >= 5) {
            std::memcpy(d.data(), &kRelayMagic, 4);
            d[4] = static_cast<uint8_t>(1 + d[4] % 14);
        }
        if (how & 64) d.resize(std::max<size_t>(d.size(), 256));
        const Address& to = at[(how >> 2) % 3];
        if (how & 32) (how & 1 ? *host : *guest).send(Address::relay(d.empty() ? 1 : d[0] % 8u), d.data(), d.size());
        else others[how % 3]->send(to, d.data(), d.size());
        if (how & 16) step();
    }
    step();
    REQUIRE(server.sessions() <= rc.max_sessions && server.clients() <= rc.max_sessions * rc.max_clients);
}

// --- messages inside a session ---

// a machine of the game with everything rac::net offers
struct Machine {
    std::unique_ptr<Session> session;
    std::unique_ptr<Lockstep> lockstep;
    std::unique_ptr<Chat> chat;
    std::unique_ptr<Presence> presence;
    std::unique_ptr<Progress> progress;
    std::unique_ptr<StartGate> gate;

    void frame(uint64_t now) {
        SessionEvent e;
        const auto take = [&] {
            if (e.kind == SessionEvent::Kind::kStarted && !lockstep) {
                LockstepConfig c{kInputSize, 3, 60};
                c.capacity = kSlots;
                c.hold_on_join = false;
                lockstep = std::make_unique<Lockstep>(*session, c);
            }
            if (!chat->on_event(e) && !presence->on_event(e) && !gate->on_event(e)) progress->on_event(e);
        };
        if (lockstep) {
            lockstep->update(now);
            while (lockstep->poll(e)) take();
            if (lockstep->needs_input()) {
                const std::vector<uint8_t> own(lockstep->local_count() * kInputSize, 1);
                lockstep->submit(own.data());
            }
            std::vector<uint8_t> all;
            for (int i = 0; i < 8 && lockstep->advance(all); ++i) {
                REQUIRE(all.size() == kSlots * kInputSize);
                lockstep->report_checksum(lockstep->tick(), 7);
            }
            for (size_t s = 0; s < kSlots; ++s) lockstep->early(lockstep->tick(), s);
            SlotEvent slot;
            while (lockstep->poll_slot_event(slot)) {}
            uint32_t tick;
            uint8_t member;
            while (lockstep->poll_desync(tick, member) || lockstep->poll_resync(tick)) {}
        } else {
            session->update(now);
            while (session->poll(e)) take();
        }
        chat->update(now), presence->update(now), progress->update(now), gate->update(now);
        ProgressEvent p;
        while (progress->poll(p)) {}
        REQUIRE(chat->lines().size() <= kChatKept);
        for (const ChatLine& l : chat->lines()) REQUIRE(l.text == chat_text(l.text) && l.name.size() <= kMaxNameSize);
        REQUIRE(session->roster().players.size() <= kMaxPlayers);
        for (const SessionPlayer& x : session->roster().players) REQUIRE(x.name == chat_text(x.name, kMaxNameSize));
    }
};

Machine machine(LoopbackNetwork& net, uint64_t seed, const Address* host, uint64_t now) {
    SessionConfig c;
    c.endpoint = endpoint_config(seed, false);
    c.local_names = {"Clank"};
    c.drop_in = true;
    Machine m;
    m.session = host ? Session::join(net.create(), c, *host, now) : Session::host(net.create(), c);
    m.chat = std::make_unique<Chat>(*m.session);
    m.presence = std::make_unique<Presence>(*m.session);
    ProgressConfig p{{Merge::kOr, Merge::kMax, Merge::kLast, Merge::kBits}};
    p.max_entries = 256, p.max_log = 512;
    m.progress = std::make_unique<Progress>(*m.session, p);
    m.gate = std::make_unique<StartGate>(*m.session, StartGateConfig{});
    REQUIRE(m.presence->valid() && m.progress->valid());
    return m;
}

// the messages of one input, from `from` to `to`, a frame now and then
template <class Step>
void say(Input& in, Endpoint& from, const PeerId& to, Step step) {
    for (int n = 0; in.left && n < 64; ++n) {
        const uint8_t how = in.u8(), type = in.u8();
        const std::vector<uint8_t> d = in.piece();
        if (how & 4) from.send_block(to, type % 48, d.data(), d.size());
        else from.send(to, static_cast<Channel>(how % 3), type % 48, d.data(), std::min(d.size(), kMaxMessageSize));
        if (how & 8) step();
    }
    for (int i = 0; i < 4; ++i) step();
}

// a guest that says anything, to a host with an honest guest: in the lobby, or in the game
void to_host(Input in) {
    LoopbackNetwork net(9);
    uint64_t now = 1'000'000;
    const bool play = in.u8() & 1;
    Machine host = machine(net, 1, nullptr, now);
    const Address at = host.session->endpoint().transport().local_address();
    Machine honest = machine(net, 2, &at, now);
    Endpoint liar(net.create(), endpoint_config(3, false));
    const PeerId peer = liar.connect(at, now);
    Event e;
    const auto step = [&] {
        now += kStep;
        net.set_time(now);
        host.frame(now), honest.frame(now);
        liar.update(now);
        while (liar.poll(e)) {}
    };
    for (int i = 0; i < 6; ++i) step();
    const uint8_t join[] = {1, 3, 'b', 'a', 'd', 0}, ready = 1;
    liar.send(peer, Channel::kReliable, 2, join, sizeof join);
    host.session->set_ready(true), honest.session->set_ready(true);
    liar.send(peer, Channel::kReliable, 5, &ready, 1);
    for (int i = 0; i < 6; ++i) step();
    REQUIRE(host.session->roster().players.size() == 3);
    if (play) REQUIRE(host.session->start(5));
    for (int i = 0; play && i < 6; ++i) step();
    say(in, liar, peer, step);
    REQUIRE(!host.session->ended() && !honest.session->ended());
}

// a host that says anything, to a guest
void to_guest(Input in) {
    LoopbackNetwork net(11);
    uint64_t now = 1'000'000;
    const bool play = in.u8() & 1;
    Endpoint liar(net.create(), endpoint_config(1, true));
    const Address at = liar.transport().local_address();
    Machine guest = machine(net, 2, &at, now);
    PeerId peer = 0;
    Event e;
    const auto step = [&] {
        now += kStep;
        net.set_time(now);
        guest.frame(now);
        liar.update(now);
        while (liar.poll(e))
            if (e.kind == Event::Kind::kConnected) peer = e.peer;
    };
    for (int i = 0; i < 6; ++i) step();
    REQUIRE(peer != 0);
    const uint8_t member = 1;
    liar.send(peer, Channel::kReliable, 3, &member, 1);
    std::vector<uint8_t> b;
    Writer w(b);
    w.u32(9), w.u8(play ? 1 : 0), w.u8(kSlots), w.varint(0), w.varint(2);
    for (uint8_t s = 0; s < 2; ++s) w.u8(s), w.u8(s), w.u8(0), w.u8(1), w.str("x");
    liar.send_block(peer, 4, b.data(), b.size());
    for (int i = 0; i < 4; ++i) step();
    if (play) {
        b.clear();
        w.u64(5), w.u32(9);
        liar.send(peer, Channel::kReliable, 6, b.data(), b.size());
    }
    for (int i = 0; i < 4; ++i) step();
    REQUIRE(guest.session->member() == 1 && (guest.lockstep != nullptr) == play);
    say(in, liar, peer, step);
}

// --- the readers of one buffer ---

void state(Input in) {
    const uint8_t how = in.u8();
    const std::vector<uint8_t> data(in.at, in.at + in.left);
    std::vector<uint8_t> memory(8 * kStatePage), out(1 + how % 65 * 64u);
    state_unpack(data.data(), data.size(), out.data(), out.size());
    const StateSource s{8, [&](uint32_t p) { REQUIRE(p < 8); return memory.data() + p * kStatePage; }, {}, {}};
    state_pages_apply(s, data.data(), data.size());
    StateJournal j;
    if (j.stage(8, {data}, how)) j.swap(s);
    for (const uint32_t p : state_pages_differing(s, data.data(), data.size(), how)) REQUIRE(p < 8);
    if (data.empty()) return;
    // (what is packed comes back)
    std::vector<uint8_t> packed, back(data.size());
    state_pack(data.data(), data.size(), packed);
    REQUIRE(state_unpack(packed.data(), packed.size(), back.data(), back.size()) && back == data);
}

void text(Input in) {
    const std::string_view t(reinterpret_cast<const char*>(in.at), in.left);
    Json j;
    Json::parse(t, j);
    SessionCode c;
    if (parse_code(t, c)) {
        SessionCode again;
        REQUIRE(parse_code(format_code(c.session, c.relay, c.key ? &*c.key : nullptr), again));
        REQUIRE(again.session == c.session && again.relay == c.relay && again.key == c.key);
    }
    DirectoryAddress d;
    parse_directory_address(t, d);
    Address::parse(std::string(t));
    const std::string line = chat_text(t, 40);
    REQUIRE(line.size() <= 40 && chat_text(line, 40) == line);
}

struct Reads {
    const char* name;
    void (*run)(Input);
};
constexpr Reads kReaders[] = {{"datagrams", datagrams}, {"relay", relay}, {"to_host", to_host}, {"to_guest", to_guest}, {"state", state}, {"text", text}};

void run(const uint8_t* data, size_t size) {
    if (size) kReaders[data[0] % std::size(kReaders)].run({data + 1, size - 1});
}

}  // namespace

#if defined(RAC_LIBFUZZER)

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    run(data, size);
    return 0;
}

#else

#include <csignal>

namespace {

std::vector<uint8_t> g_input;
char g_say[200];

void keep_input() {
    std::fputs(g_say, stderr);
    if (std::FILE* f = std::fopen("fuzz-input.bin", "wb")) {
        std::fwrite(g_input.data(), 1, g_input.size(), f);
        std::fclose(f);
    }
}
void stopped(int sig) {
    keep_input();
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

struct Random {
    uint64_t z;
    uint64_t next() {
        uint64_t x = z += 0x9e3779b97f4a7c15ull;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return x ^ (x >> 31);
    }
    size_t below(size_t n) { return static_cast<size_t>(next() % n); }
    // numbers that readers trip on, more often than chance gives them
    uint8_t byte() {
        static constexpr uint8_t kEdges[] = {0, 1, 2, 4, 0x7f, 0x80, 0xfe, 0xff};
        return next() % 3 ? kEdges[below(std::size(kEdges))] : static_cast<uint8_t>(next());
    }
};

std::vector<uint8_t> make(Random& r, size_t reader) {
    std::vector<uint8_t> v{static_cast<uint8_t>(reader)};
    if (reader >= 4) {
        const size_t n = r.below(reader == 4 ? 6000 : 80);
        static constexpr char kText[] = "{}[]\":,\\u00e9-+.0123456789eE@#K7QM-2XA tfn";
        for (size_t i = 0; i < n; ++i) v.push_back(reader == 5 && r.below(8) ? static_cast<uint8_t>(kText[r.below(sizeof kText - 1)]) : r.byte());
        return v;
    }
    v.push_back(r.byte());
    for (size_t k = 1 + r.below(12); k > 0; --k) {
        v.push_back(static_cast<uint8_t>(r.next()));
        if (reader >= 2) v.push_back(static_cast<uint8_t>(r.next()));  // (the message's type)
        const size_t n = r.below(4) ? r.below(48) : r.below(1400);
        v.push_back(static_cast<uint8_t>(n)), v.push_back(static_cast<uint8_t>(n >> 8));
        for (size_t i = 0; i < n; ++i) v.push_back(r.byte());
    }
    return v;
}

}  // namespace

int main(int argc, char** argv) {
    for (const int sig : {SIGABRT, SIGSEGV, SIGFPE, SIGILL}) std::signal(sig, stopped);
    if (argc == 2 && std::strspn(argv[1], "0123456789") != std::strlen(argv[1])) {
        std::FILE* f = std::fopen(argv[1], "rb");
        if (!f) return std::fprintf(stderr, "cannot read %s\n", argv[1]), 2;
        std::vector<uint8_t> v(1 << 20);
        v.resize(std::fread(v.data(), 1, v.size(), f));
        std::fclose(f);
        run(v.data(), v.size());
        return std::printf("ok\n"), 0;
    }
    const size_t rounds = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 300;
    const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
    for (size_t k = 0; k < std::size(kReaders); ++k) {
        Random r{seed * 1000 + k};
        for (size_t i = 0; i < rounds; ++i) {
            g_input = make(r, k);
            std::snprintf(g_say, sizeof g_say, "net_fuzz_readers: %s, round %zu, seed %llu (fuzz-input.bin)\n", kReaders[k].name, i,
                          static_cast<unsigned long long>(seed));
            run(g_input.data(), g_input.size());
        }
    }
    std::printf("net_fuzz_readers: ok\n");
    return 0;
}

#endif

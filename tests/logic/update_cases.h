// Included by crate_test.cpp. Use the update entry itself for each state.
// Only the common states are selected for the layout whose other states
// belong to its own game. Batch 65 checks that game's complete update.
struct UpdateEntry {
    uint32_t update, frame, save_ra, frame_word, hero, hit, tick, beep, flash, shatter, drops, random;
};
constexpr UpdateEntry updates[] = {
    {0x2cf218, 0xc0, 0xa0, 0x15f5cc, 0x1413dc, 0x25a420, 0x1fefc8, 0x28dbe8, 0x2502f0, 0x2d09b8, 0x2d0538, 0x257be8},
    {0x391080, 0x90, 0x78, 0x1b2088, 0x18c0bc, 0x312b68, 0x2e3140, 0x355780, 0x307ec8, 0x3922b0, 0x392158, 0x310580},
    {0x33a5c0, 0xa0, 0x88, 0x1dfbc0, 0x1a71ac, 0x444358, 0x40baf0, 0x4a7200, 0x438908, 0x33be30, 0x33b940, 0x4408c0}};
constexpr uint32_t kInit = 0x33ae40, kCallback = kArea + 0x1900;
constexpr uint32_t kDamage = kArea + 0x1700, kClass = kArea + 0x1800;
template <int N> struct UpdateCalls;
template <int N> struct Description : Game<N> {
    using Calls = UpdateCalls<N>;
    static constexpr auto u = updates[N - 1];
    static constexpr bool kRestackOnReturn = N == 1;
    static constexpr uint16_t kFloorFlags = N == 1 ? 0x1000 : 0;
    static constexpr uint32_t kKill = N == 3 ? 0x2000000 : 0x1000000, kCollision = N == 1 ? 0x94 : 0x98;
    static constexpr moby::Field<uint8_t> hit_index{N == 1 ? 0xa4 : 0xa8};
    static uint32_t frame() { return ee_read<uint32_t>(u.frame_word); }
    static int frames(int n) { return n; }
};

template <int N> struct Fixture final : logic::CrateBehaviour<Description<N>> {
    using Base = logic::CrateBehaviour<Description<N>>;
    using Box = typename Base::Object;
    using typename Base::Hit;
    static void start(Box m, UpdateCalls<N>& c) { Base::initialize(m, c); }
    void update(Box m, UpdateCalls<N>& c) const override {
        const auto p = logic::Crate<Description<N>>::vars(m);
        if constexpr (N == 1) {
            ee_write(data(0) + 0xfc, Description<N>::frame());
            c.mark_top(p);
            Base::timed_state(m, c.take_hit(m), c);
            m.hit_index() = 255;
        } else {
            if constexpr (N == 3) {
                if (m.kind() == 506) {
                    c.event(0x436220);
                    return;
                }
                if ((m.flags() & 128) && ee_read<int>(0x1d545c) == 4) return;
                if (!m.state()) c.event(0x33ae40);
                c.event(0x448e90);
                if (c.seed & 1) return;
            }
            Base::active(m, c);
        }
    }
};

template <int N> struct UpdateCalls : logic::CrateStack<Description<N>> {
    using G = Description<N>;
    using Box = moby::Moby<G>;
    using Vars = typename logic::Crate<G>::Vars;
    static constexpr auto u = G::u;
    uint32_t seed;
    std::vector<uint32_t> calls;
    void event(uint32_t addr) { calls.push_back(addr); }
    uint32_t take_hit(Box) {
        event(u.hit);
        return seed & 2 ? kDamage : 0;
    }
    void mark_top(Vars p) {
        const auto addr = p.address() + (N == 3 ? 0x4e : 0x3e);
        ee_write<uint16_t>(addr, ee_read<uint16_t>(addr) | 1);
    }
    void enter_state(Box, uint32_t, bool) {}
    bool countdown(uint32_t) {
        event(u.tick);
        return seed & 4;
    }
    int hero_substate() { return ee_read<int>(u.hero); }
    void beep(Box) { event(u.beep); }
    uint8_t short_fuse() {
        event(u.random);
        if constexpr (N == 1) event(0x1fef10);
        if constexpr (N != 3) event(N == 1 ? 0x200250 : 0x2e45b8);
        return 9;
    }
    void blow_up(Box) {
        event(u.shatter);
        event(u.drops);
    }
    void break_on_contact(Box m) { blow_up(m); }
    void break_on_hit(Box m, uint32_t) { blow_up(m); }
    void initial_state(Box m) {
        if constexpr (N == 2) Fixture<N>::start(m, *this);
    }
    bool is_crate(uint32_t a, logic::CrateCheck) {
        event(G::e.crate);
        return a == object(1);
    }
    void clear_motion(uint32_t v) {
        if constexpr (N == 3)
            ee_write(v, Quad{});
        else
            event(0x2e3438);
    }
    void place(Box m, Vars p) {
        if constexpr (N == 3) {
            if (!ee_read<uint32_t>(0x1d673c)) return;
            m.flags() = m.flags() | 0x100;
            event(0x44df40);
            event(0x44e358);
            // The scale helpers leave both vectors zero for this fixture.
            event(0x40c0f0);
            event(0x40c0f0);
            ee_write(kStack + 0x40, Quad{1, 2, 3, 0});
            ee_write(kStack + 0x50, Quad{1, 2, 3, 0});
            event(G::e.ray);
            if (seed & 2) {
                ee_write(m.position(), ee_read<Quad>(G::e.hit + 0x20));
                event(0x44df40);
                event(0x44e358);
            }
            p.unknown_2c() = 1;
        }
    }
    void init(Box m, Vars p) {
        if (ee_read<int>(p.address() + 0xb0) > 0) {
            event(0x438468);
            ee_write<uint8_t>(p.address() + 0xbe, 7);
            ee_write<int>(p.address() + 0xb0, -1);
            event(kCallback);
            return;
        }
        Fixture<N>::start(m, *this);
    }
    void settle(Box) { event(G::e.settle); }
    uint32_t companion(Box, bool) {
        event(N == 2 ? 0x394e90 : 0x3015f0);
        return object(4);
    }
    void special_companion(Box m, Vars p) {
        if (N == 3 && m.kind() == 506) {
            event(0x3d3150);
            p.companion() = object(2);
        }
    }
    bool moving(uint32_t) {
        if constexpr (N == 3) event(0x40bef8);
        return N == 3 && (seed & 8);
    }
    void stack(Box) { event(N == 2 ? 0x3927e8 : 0x33c4d0); }
    bool reset_age(Box) {
        event(N == 2 ? 0x31f058 : 0x452ec8);
        return seed & 16;
    }
    bool hero_touches(Box m) { return N == 2 ? this->touches(m, 0x189e20, 0x270, 0x588) : this->touches(m, 0x1a4be0, 0x290, 0x538); }
    bool breaks(Box m, typename Fixture<N>::Hit hit) {
        if (N == 3 && m.kind() == 504)
            return hit.source().address() && (hit.source().kind() == 71 || hit.source().kind() == 0) && ee_read<int>(0x1a5e08) == 9;
        return m.kind() != 502 || (hit.kind() & 0x20000) || (N == 3 && hit.source().kind() == 505);
    }
    void retire(Box) { event(G::e.retire); }
    void hide(Box) {
        if (N == 3) event(0x4a6df8);
    }
    void blast(Box m, Vars) {
        const auto record = kStack + (N == 3 ? 16 : 0);
        const auto center = record + 0x30;
        this->blast_record(m, record);
        event(N == 3 ? 0x40c0f0 : 0x2e3738);
        if (N == 2) {
            event(0x2e3470);
            event(0x2e45a8);
        } else
            ee_write(center, Quad{1, 2, 3, 0});
        ee_write(record + 0x14, 0x30000u);
        event(N == 2 ? 0x2d68b8 : 0x3fb1d0);
        event(N == 2 ? 0x2d68b8 : 0x3fb1d0);
        if (seed & 8) {
            if (N == 3) ee_write<int>(kStack, -1);
            event(N == 2 ? 0x312d78 : 0x4445e0);
        }
    }
    uint8_t respawn_time() {
        event(N == 2 ? 0x310528 : 0x440878);
        return 37;
    }
    bool off_screen(Box m) {
        this->top(m, kStack + (N == 3 ? 16 : 0));
        event(N == 2 ? 0x2e4680 : 0x40d0c0);
        return seed & 16;
    }
    void prepare_respawn(Box m) {
        if (N == 3) m.unknown_0x7f() = 0;
    }
    void show(Box) { event(N == 2 ? 0x310418 : 0x441fb8); }
    uint16_t visible_flags(Box m) { return N == 2 ? 0x1000 : m.class_flags() & 0x1000; }
    uint32_t cursor(uint32_t addr, bool start, uint32_t a) {
        event(start ? G::e.first : G::e.next);
        const auto value = start ? (seed & 8 ? object(0) : 0) : a == object(0) ? object(1) : 0;
        ee_write(addr, value);
        return value;
    }
    uint32_t respawn_first(Box) { return cursor(kStack + (N == 2 ? 0x40 : 0x50), true, 0); }
    uint32_t respawn_next(uint32_t a) { return cursor(kStack + (N == 2 ? 0x40 : 0x50), false, a); }
    float distance_xy(Box, Box) {
        event(N == 2 ? 0x2e3650 : 0x40bfe8);
        return seed & 32 ? 0 : 1;
    }
    float floor(Box) {
        event(N == 2 ? 0x311a00 : 0x443140);
        return 15;
    }
};

template <int N> void update_hooks(EeInterpreter& ee, UpdateCalls<N>& c, uint32_t begin, uint32_t end) {
    // Run the actual colour setter, including its store, inside the EE update.
    // Keep an independent log of the remaining service boundaries.
    if (begin == kInit) ee.set_hook(kCallback, [&](EeCpu&) { c.event(kCallback); });
    for (auto pc = begin; pc < end; pc += 4) {
        const auto word = ee_read<uint32_t>(pc);
        if (word >> 26 != 3) continue;
        const auto fn = (word & 0x3ffffff) * 4;
        if (fn == updates[N - 1].flash) continue;
        ee.set_hook(fn, [&c, fn](EeCpu& cpu) {
            constexpr auto u = updates[N - 1];
            constexpr auto e = games[N - 1];
            if (fn == e.first || fn == e.next) {
                c.cursor(cpu.r32(4), fn == e.first, cpu.r32(5));
                return;
            }
            if (fn == 0x1fef20) {
                cpu.set32(2, cpu.r32(4));
                return;
            }
            c.event(fn);
            if (fn == u.hit)
                cpu.set32(2, c.seed & 2 ? kDamage : 0);
            else if (fn == u.tick)
                cpu.set32(2, c.seed & 4);
            else if (fn == u.random)
                cpu.fpr[0] = 9;
            else if (fn == 0x2e45b8 || fn == 0x200250)
                cpu.set32(2, 9);
            else if (fn == 0x448e90)
                cpu.set32(2, !(c.seed & 1));
            else if (fn == 0x40bef8)
                cpu.fpr[0] = c.seed & 8 ? 1 : 0;
            else if (fn == e.crate)
                cpu.set32(2, cpu.r32(4) == object(1));
            else if (fn == 0x394e90 || fn == 0x3015f0)
                cpu.set32(2, object(4));
            else if (fn == 0x438468)
                cpu.set32(2, kClass);
            else if (fn == 0x3d3150)
                cpu.set32(2, object(2));
            else if (fn == e.ray)
                cpu.set32(2, c.seed & 2);
            else if (fn == 0x31f058 || fn == 0x452ec8)
                cpu.set32(2, c.seed & 16);
            else if (fn == 0x2d68b8 || fn == 0x3fb1d0)
                cpu.set32(2, c.seed & 8);
            else if (fn == 0x310528 || fn == 0x440878)
                cpu.set32(2, 37);
            else if (fn == 0x2e4680 || fn == 0x40d0c0)
                cpu.set32(2, c.seed & 16 ? -1 : 0);
            else if (fn == 0x2e3650 || fn == 0x40bfe8)
                cpu.fpr[0] = c.seed & 32 ? 0 : 1;
            else if (fn == 0x311a00 || fn == 0x443140)
                cpu.fpr[0] = 15;
        });
    }
}

template <int N, bool init = false> bool update_cases(int cases) {
    using G = Description<N>;
    constexpr auto u = G::u;
    constexpr auto e = G::e;
    constexpr auto a = object(0);
    const moby::Moby<G> m(a);
    EeInterpreter ee;
    UpdateCalls<N> services{};
    static_assert(!init || N == 3);
    Coverage cov;
    auto body = e;
    body.settle = init ? kInit : u.update;
    body.end = N == 3 && !init ? kInit : e.settle;
    update_hooks(ee, services, body.settle, body.end);
    cov.install(ee, body);
    if constexpr (N == 1) {
        // Only the timer cases of this switch live in the engine.
        std::erase_if(cov.branches, [](auto& entry) {
            const auto pc = entry.first;
            return !(pc >= 0x2cf6a4 && pc < 0x2cf6cc) && !(pc >= 0x2cfaec && pc < 0x2cfc8c);
        });
    }
    std::mt19937 rng(401);
    auto* ram = ee_get_ram_base();
    std::vector<uint8_t> initial(kEnd - kArea), expected(initial.size());
    std::vector<std::pair<uint32_t, uint32_t>> writes;
    ee.set_write_log(&writes);
    for (int i = 0; i < cases; ++i) {
        std::fill(ram + kArea, ram + kEnd, 0);
        const uint32_t seed = rng();
        services = {{}, seed, {}};
        auto native = services;
        G::vars.at(a) = data(0);
        G::vars.at(object(1)) = data(1);
        const auto p = logic::Crate<G>::vars(m);
        constexpr int kinds[] = {500, 501, 502, 504, 505, 505, 506, 511, 512};
        constexpr int timers[] = {2, 4, 5};
        m.kind() = N == 1 ? 505 : kinds[rng() % 9];
        m.state() = N == 1 ? timers[i % 3] : i % 8;
        m.group() = rng() % 2 ? 255 : 2;
        m.flags() = rng();
        m.colour() = rng();
        m.timer() = rng();
        m.count() = rng() % 4;
        m.unknown_0x7f() = 2;
        ee_write(m.position(), Quad{1, 2, 3, 1});
        ee_write(a + 0x24, kClass);
        ee_write(kClass + 0x10, 0x1490u);
        ee_write<uint16_t>(kClass + 0x44, rng());
        ee_write<uint32_t>(u.frame_word, 12);
        p.stack_frame() = rng() % 2 ? 12 : 11;
        p.saved_colour() = rng();
        if constexpr (N != 1) p.age() = 71;
        p.flags() = N == 1 ? 0 : rng();
        p.blast_age() = rng() % 32;
        p.respawn() = rng() % 2;
        p.delay() = rng() % 4 ? 0 : 255;
        p.unknown_2c() = rng() % 2;
        G::state.at(object(1)) = rng() % 3 ? 1 : 4;
        if constexpr (N != 1) {
            if (rng() % 2) p.above() = object(1 + rng() % 2);
            if (rng() % 2) p.below() = object(1 + rng() % 2);
            if (rng() % 2) ee_write(data(1) + G::kLinks, object(3));
            const uint32_t hero = N == 2 ? 0x189e20 : 0x1a4be0;
            const uint32_t delta = N == 2 ? 0 : 0x20;
            const uint32_t offsets[] = {0x270 + delta, 0x26c + delta, 0x33c + delta, N == 2 ? 0x588u : 0x538u};
            for (unsigned j = 0; j < 4; ++j) ee_write(hero + offsets[j], ((seed >> 5) & 7) == j ? a : 0u);
            ee_write<uint16_t>(hero + 0x34e + delta, rng() % 2);
            ee_write<int>(0x1d545c, rng() % 3 ? 0 : 4);
            ee_write<int>(0x1a5e08, rng() % 2 ? 9 : 0);
        }
        ee_write(u.hero, i / 3 % 3 == 0 ? 15 : i / 3 % 3 == 1 ? 22 : 0);
        constexpr int sources[] = {0, 71, 505, 8};
        G::kind.at(object(3)) = sources[rng() % 4];
        ee_write(kDamage + 0x20, m.kind() == 504 && rng() % 4 == 0 ? 0 : object(3));
        ee_write(kDamage + 0x24, N != 1 && rng() % 4 == 0 ? G::kKill : rng() % 2 ? 0x20000u : 0u);
        ee_write(kDamage + 0x2c, rng() % 3 ? 3.0f : 0.0f);
        if constexpr (init) {
            ee_write(kClass, kCallback);
            ee_write<int>(p.address() + 0xb0, rng() % 3 - 1);
            ee_write(0x1d673c, uint32_t(rng() % 2));
            ee_write(e.hit + 0x20, Quad{4, 5, 6, 1});
            ee_write(p.motion(), Quad{3, 2, 1, 0});
            p.companion() = object(1);
        }
        std::copy(ram + kArea, ram + kEnd, initial.begin());
        ee.cpu() = {};
        ee.cpu().vu0 = &ee.vu0();
        ee.cpu().set32(29, kStack + (init ? 0xe0 : u.frame));
        writes.clear();
        if (!ee.call(body.settle, {a}, e.gp, 10000)) {
            std::fprintf(stderr, "update EE %s\n", ee.error().c_str());
            return false;
        }
        for (auto [addr, size] : writes)
            if (addr < kArea || addr + size > kEnd) {
                std::fprintf(stderr, "unexpected update write %08x\n", addr);
                return false;
            }
        std::copy(ram + kArea, ram + kEnd, expected.begin());
        std::copy(initial.begin(), initial.end(), ram + kArea);
        ee_journal_begin();
        ee_write<uint64_t>(kStack + (init ? 0xd8 : u.save_ra), -16);
        if constexpr (init)
            native.init(m, p);
        else
            Fixture<N>{}.update(m, native);
        std::vector<EeByteRun> runs;
        ee_journal_commit(runs);
        for (const auto& run : runs)
            if (run.addr < kArea || run.addr + run.after.size() > kEnd) return false;
        if (std::memcmp(expected.data(), ram + kArea, expected.size()) || services.calls != native.calls) {
            std::fprintf(stderr, "%08x case %d seed %08x, kind %d state %d\n", body.settle, i, seed, int(m.kind()), initial[a - kArea + 0x20]);
            for (auto& log : {services.calls, native.calls}) {
                for (auto fn : log) std::fprintf(stderr, " %x", fn);
                std::fprintf(stderr, "\n");
            }
            for (size_t j = 0; j < expected.size(); ++j)
                if (expected[j] != ram[kArea + j])
                    std::fprintf(stderr, "%08x EE %02x native %02x\n", unsigned(kArea + j), expected[j], ram[kArea + j]);
            return false;
        }
    }
    std::printf("%08x matched %d %s calls including stack\n", body.settle, cases, init ? "initializer" : "update");
    return cov.report(body);
}

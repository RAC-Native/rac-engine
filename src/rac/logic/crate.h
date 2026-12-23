#pragma once
#include <array>
#include <bit>
#include <rac/moby/view.h>

namespace RAC_PS2_NS::logic {

template <class G> struct Crate {
    using Object = moby::Moby<G>;
    using Calls = typename G::Calls;
    // The block from the neighbour links to the slot time. See the three crate_settle
    // entries in docs/shared-logic.md. Its first word moves, its internal offsets agree.
    class Vars {
        uint32_t ea_;
        template <class T> auto field(uint32_t offset) const { return moby::Ref<T>(ea_ + offset); }

    public:
        explicit Vars(uint32_t base) : ea_(base + G::kLinks) {}
        uint32_t address() const { return ea_ - G::kLinks; }
        auto above() const { return field<uint32_t>(0); }
        auto below() const { return field<uint32_t>(4); }
        auto unknown_08() const { return field<uint32_t>(8); }
        auto flags() const { return field<uint32_t>(0x0c); }
        auto height() const { return field<float>(0x10); }
        auto stack_frame() const { return field<uint32_t>(0x14); }
        auto path() const { return field<int32_t>(0x20); }
        auto pose() const { return field<uint16_t>(0x24); }
        auto unknown_26() const { return field<int16_t>(0x26); }
        auto unknown_2c() const { return field<uint32_t>(0x2c); }
        uint32_t ride_position() const { return ea_ + 0x30; }
        uint32_t ride_angles() const { return ea_ + 0x40; }
        auto platform() const { return field<uint32_t>(0x50); }
        auto lift() const { return field<float>(0x54); }
        auto slot_time() const { return field<int32_t>(0x58); }
        auto unknown_5c() const { return field<uint32_t>(0x5c); }
    };
    static Vars vars(Object m) { return m.template vars<Vars>(); }
    static void crate_settle(Object m, Calls &calls);

private:
    static bool start(Object m, Vars p, Calls &c) {
        if (m.kind() == 500 && c.rand_mod(2) && m.x_angle() == 0 && m.y_angle() == 0)
            m.z_angle() = c.angle_add(m.z_angle(), std::bit_cast<float>(G::kQuarterTurn));
        if (G::has_slot(m.kind()) && m.slot() != 0xff && ee_read<int32_t>(G::at(G::kSlots) + 4u * m.slot()) < p.slot_time()) {
            c.retire(m);
            return false;
        }
        // A variable block can straddle two journal pages. Touch the pose first.
        const auto flags = p.flags() | 1u;
        p.pose() = m.pose_count();
        p.height() = 1.0f;
        p.flags() = flags;
        return true;
    }

    static void ride(Object m, Vars p, Calls &c, bool alone) {
        if (!c.platform_data(c.hit()))
            return;
        // The group pass tests the exhausted first cursor here, not the current crate.
        if (alone && m.address())
            m.unknown_0x36() = 0x7f80;
        c.attach(m, c.hit(), p.ride_position(), p.ride_angles(), alone);
        p.lift() = 0.0f;
        if (!alone)
            p.flags() = p.flags() | 8u;
        p.platform() = c.hit();
    }

    static void land(Object m, Vars p, Calls &c, bool alone) {
        if (!start(m, p, c))
            return;
        if (!c.ray_down(m, 0.5f, false)) {
            p.below() = 0;
            return;
        }
        const Object hit(c.hit());
        if (!hit.address()) {
            m.z() = c.hit_z();
            p.below() = 0;
            return;
        }
        const bool crate = c.is_crate(hit.address());
        if (alone) {
            if (crate)
                return;
            p.below() = 0;
            p.flags() = p.flags() | 8u;
            ride(m, p, c, true);
            return;
        }
        if (!crate && static_cast<uint16_t>(hit.kind()) - 0x128u >= 2u) {
            p.below() = 0;
            m.unknown_0x30() = 0xff;
            p.flags() = p.flags() | 8u;
        } else if (!vars(hit).address() || hit.group() != m.group()) {
            p.below() = 0;
        } else if (!c.is_crate(hit.address())) {
            if constexpr (G::kCarryUnknown2c)
                p.unknown_2c() = 0;
            p.below() = 0;
            m.z() = c.hit_z();
        } else {
            p.below() = c.hit();
            const Object below(c.hit());
            copy_quad(m.position(), below.position());
            c.add_up(m, below);
            const Vars base = vars(Object(c.hit()));
            if (c.is_crate(m.address()))
                base.above() = m.address();
            else {
                c.invalid_link();
                base.above() = 0;
            }
        }
    }

    static void copy_quad(uint32_t to, uint32_t from) { ee_write(to, ee_read<std::array<uint32_t, 4>>(from)); }

    static void advance_path(Vars p) {
        if (p.path() == -1)
            return;
        const auto path = G::path(p.path());
        const int32_t n = path.count();
        const uint32_t state = path.word(0);
        if (!n || state == 1 || state == 3 || state == 0x111) {
            p.path() = -1;
        } else if (state - 0x11u < 0x100u) {
            if (static_cast<int32_t>(state - 0x10u) < n)
                path.set_word(0, state + 1);
            else
                p.path() = -1;
        } else {
            // The first iteration also clears the 0x11 just written.
            path.set_word(0, 0x11);
            for (int32_t i = 0; i < G::path(p.path()).count(); ++i)
                G::path(p.path()).set_word(i, 0);
        }
    }

    static void pass_up(Object m, Vars p) {
        if (p.below()) {
            const Vars q = vars(Object(p.below()));
            if (q.address()) {
                if constexpr (G::kCarryUnknown2c)
                    p.unknown_2c() = q.unknown_2c();
                if (q.platform()) {
                    m.unknown_0x30() = 0xff;
                    p.flags() = p.flags() | 8u;
                    copy_quad(p.ride_position(), q.ride_position());
                    copy_quad(p.ride_angles(), q.ride_angles());
                    p.platform() = q.platform();
                    p.lift() = q.lift() + 1.0f;
                }
            }
        }
        if ((p.unknown_26() || G::has_slot(m.kind())) && p.above())
            advance_path(p);
    }
};

// orig: 0x002cfcb8 / 0x003918d0 / 0x0033b0d0
template <class G> void Crate<G>::crate_settle(Object m, Calls &c) {
    const Vars p = vars(m);
    c.begin_settle(m);
    const uint8_t group = m.group();
    p.flags() = p.flags() | 4u;
    if (group == 0xff) {
        land(m, p, c, true);
        return;
    }
    for (uint32_t a = c.first(0, group); a; a = c.next(0, a)) {
        const Object member(a);
        if (c.is_crate(a))
            land(member, vars(member), c, false);
    }
    for (uint32_t a = c.first(1, group); a; a = c.next(1, a)) {
        const Object bottom(a);
        const Vars base = vars(bottom);
        if (!c.is_crate(a) || base.below())
            continue;
        if (c.ray_down(bottom, base.height() * 0.5f, true) && c.hit())
            ride(bottom, base, c, false);
        for (uint32_t link = a; link;) {
            c.stack_cursor(link);
            const Object cur(link);
            const Vars v = vars(cur);
            pass_up(cur, v);
            link = v.above();
        }
        c.stack_cursor(0);
    }
    // Preserve this walk even though the game discards the distances.
    for (uint32_t a = c.first(0, group); a; a = c.next(0, a)) {
        if (!c.is_crate(a))
            continue;
        for (uint32_t b = c.next(2, a); b; b = c.next(2, b))
            if (c.is_crate(b))
                c.distance(Object(a), Object(b));
    }
}

template <class G> struct CrateBehaviour {
    using Object = moby::Moby<G>;
    using Calls = typename G::Calls;
    virtual void update(Object m, Calls &calls) const = 0;

protected:
    static void validate_links(Object m, Calls &c) {
        const auto p = Crate<G>::vars(m);
        if (p.above() && !c.is_crate(p.above()))
            p.above() = 0;
        if (p.below() && !c.is_crate(p.below()))
            p.below() = 0;
    }
    static void settle_if_needed(Object m, Calls &c) {
        if (!(Crate<G>::vars(m).flags() & 1u))
            Crate<G>::crate_settle(m, c);
    }
};
} // namespace RAC_PS2_NS::logic

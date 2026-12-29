#pragma once
#include <array>
#include <bit>
#include <rac/moby/colour.h>

namespace RAC_PS2_NS::logic {

// A translated helper may observe its return address. Identify the caller
// without putting PCs or register conventions in the common traversal.
enum class CrateCheck { Above, Below, SingleHit, Member, GroupHit, Support, Link, Bottom, PairFirst, PairSecond };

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
        auto saved_colour() const { return field<uint64_t>(0x18); }
        auto respawn() const { return field<uint8_t>(0x28); }
        uint32_t delay_address() const { return ea_ + 0x29; }
        auto delay() const { return field<uint8_t>(0x29); }
        auto blast_age() const { return field<uint8_t>(0x2a); }
        auto path() const { return field<int32_t>(0x20); }
        auto pose() const { return field<uint16_t>(0x24); }
        auto unknown_26() const { return field<int16_t>(0x26); }
        auto unknown_2c() const { return field<uint32_t>(0x2c); }
        uint32_t ride_position() const { return ea_ + 0x30; }
        uint32_t ride_angles() const { return ea_ + 0x40; }
        auto platform() const { return field<uint32_t>(0x50); }
        auto lift() const { return field<float>(0x54); }
        auto slot_time() const { return field<int32_t>(0x58); }
        uint32_t motion() const { return ea_ - 0x10; }
        auto companion() const { return field<uint32_t>(0x5c); }
        auto age() const { return field<uint32_t>(0x60); }
    };
    static Vars vars(Object m) { return m.template vars<Vars>(); }
    static void crate_settle(Object m, Calls& calls);

  private:
    static bool start(Object m, Vars p, Calls& c) {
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

    static void ride(Object m, Vars p, Calls& c, bool alone) {
        if (!c.platform_data(c.hit())) return;
        // The group pass tests the exhausted first cursor here, not the current crate.
        if (alone && m.address()) m.unknown_0x36() = 0x7f80;
        c.attach(m, c.hit(), p.ride_position(), p.ride_angles(), alone);
        p.lift() = 0.0f;
        if (!alone) p.flags() = p.flags() | 8u;
        p.platform() = c.hit();
    }

    static void land(Object m, Vars p, Calls& c, bool alone) {
        if (!start(m, p, c)) return;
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
        const bool crate = c.is_crate(hit.address(), alone ? CrateCheck::SingleHit : CrateCheck::GroupHit);
        if (alone) {
            if (crate) return;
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
        } else if (!c.is_crate(hit.address(), CrateCheck::Support)) {
            if constexpr (G::kCarryUnknown2c) p.unknown_2c() = 0;
            p.below() = 0;
            m.z() = c.hit_z();
        } else {
            p.below() = c.hit();
            const Object below(c.hit());
            copy_quad(m.position(), below.position());
            c.add_up(m, below);
            const Vars base = vars(Object(c.hit()));
            if (c.is_crate(m.address(), CrateCheck::Link))
                base.above() = m.address();
            else {
                c.invalid_link();
                base.above() = 0;
            }
        }
    }

    static void copy_quad(uint32_t to, uint32_t from) { ee_write(to, ee_read<std::array<uint32_t, 4>>(from)); }

    static void advance_path(Vars p) {
        if (p.path() == -1) return;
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
                if constexpr (G::kCarryUnknown2c) p.unknown_2c() = q.unknown_2c();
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
        if ((p.unknown_26() || G::has_slot(m.kind())) && p.above()) advance_path(p);
    }
};

// orig: 0x002cfcb8 / 0x003918d0 / 0x0033b0d0
template <class G> void Crate<G>::crate_settle(Object m, Calls& c) {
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
        if (c.is_crate(a, CrateCheck::Member)) land(member, vars(member), c, false);
    }
    for (uint32_t a = c.first(1, group); a; a = c.next(1, a)) {
        const Object bottom(a);
        const Vars base = vars(bottom);
        if (!c.is_crate(a, CrateCheck::Bottom) || base.below()) continue;
        if (c.ray_down(bottom, base.height() * 0.5f, true) && c.hit()) ride(bottom, base, c, false);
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
        if (!c.is_crate(a, CrateCheck::PairFirst)) continue;
        for (uint32_t b = c.next(2, a); b; b = c.next(2, b))
            if (c.is_crate(b, CrateCheck::PairSecond)) c.distance(Object(a), Object(b));
    }
}

template <class G> struct CrateBehaviour {
    using Object = moby::Moby<G>;
    using Calls = typename G::Calls;
    virtual void update(Object m, Calls& calls) const = 0;

  protected:
    // The later updates share this sequence, including the point at which a class
    // switches to its next state. Their callers decide when initialization runs.
    static void initialize(Object m, Calls& c) {
        const auto p = Crate<G>::vars(m);
        validate_links(m, c);
        c.clear_motion(p.motion());
        m.state() = 1;
        p.unknown_08() = 0;
        if (m.kind() == 511) p.stack_frame() = p.stack_frame() + 1;
        c.place(m, p);
        if (!p.unknown_2c()) {
            p.flags() = p.flags() | 0x14u;
            if (!(p.flags() & 1u)) c.settle(m);
        }
        p.companion() = 0;
        if (m.kind() == 511)
            p.unknown_26() = 100;
        else if (G::has_slot(m.kind()))
            p.companion() = c.companion(m, m.kind() == 512);
        else
            c.special_companion(m, p);
    }

    struct Hit {
        uint32_t ea;
        uint32_t kind() const { return ee_read<uint32_t>(ea + 0x24); }
        Object source() const { return Object(ee_read<uint32_t>(ea + 0x20)); }
        float damage() const { return ee_read<float>(ea + 0x2c); }
    };

    static void arm(Object m, Hit hit, Calls& c) {
        m.state() = 5;
        m.timer() = (hit.kind() & 0x20000) ? 1 : c.short_fuse();
        Crate<G>::vars(m).saved_colour() = m.colour();
    }

    static void active(Object m, Calls& c) {
        const auto p = Crate<G>::vars(m);
        if (((p.flags() & 12) && p.stack_frame() != G::frame()) || c.moving(p.motion())) c.stack(m);
        if (!p.above()) c.mark_top(p);
        Hit hit{c.take_hit(m)};
        const bool killed = hit.ea && hit.kind() == G::kKill;
        if (killed) hit.ea = 0;
        c.enter_state(m, hit.ea, killed);
        if (timed_state(m, hit.ea, c)) return;
        switch (m.state()) {
        case 0:
            c.initial_state(m);
            return;
        case 1:
            if (c.reset_age(m)) p.age() = 0;
            if (m.kind() == 505 && (c.hero_touches(m) || killed)) {
                if (c.hero_substate() == 15)
                    c.break_on_contact(m);
                else {
                    m.timer() = 0;
                    m.state() = 5;
                }
                return;
            }
            if (!hit.ea || !(hit.damage() > 0)) return;
            if (m.kind() == 505) {
                arm(m, hit, c);
            } else if (c.breaks(m, hit)) {
                c.break_on_hit(m, hit.ea);
            }
            break;
        case 3:
            if (m.kind() == 505 && p.blast_age() <= 20) {
                c.blast(m, p);
                p.blast_age() = p.blast_age() + 1;
            } else {
                if (!p.respawn()) {
                    c.retire(m);
                    return;
                }
                m.collision() = 0;
                m.flags() = (m.flags() | 0x41) & 0xefff;
                c.hide(m);
                if (m.count() >= 2) m.count() = 1;
                m.state() = 6;
                if (p.delay() != 0xff) p.delay() = c.respawn_time();
            }
            break;
        case 6:
            p.age() = p.age() + 1;
            if (p.delay() == 0xff) return;
            if (c.off_screen(m) && c.countdown(p.delay_address())) {
                c.prepare_respawn(m);
                if (m.group() == 0xff) {
                    c.show(m);
                    m.flags() = (m.flags() & 0xffbe) | c.visible_flags(m);
                    m.collision() = m.class_collision();
                    return;
                }
                respawn_stack(m, c);
            }
            break;
        default:
            return;
        }
        m.hit_index() = 0xff;
    }

    static void respawn_stack(Object m, Calls& c) {
        const auto p = Crate<G>::vars(m);
        for (auto a = c.respawn_first(m); a; a = c.respawn_next(a)) {
            const Object other(a);
            if (a == m.address() || c.distance_xy(m, other) > 0.1f || other.state() != 1) continue;
            const auto below = Crate<G>::vars(other);
            if (below.above()) continue;
            ee_write(m.position(), ee_read<std::array<float, 4>>(other.position()));
            m.z() = m.z() + 1.0f;
            below.above() = m.address();
            p.above() = 0;
            p.below() = a;
            m.draw() = 1;
            m.state() = 1;
            m.flags() = (m.flags() & 0xfffe) | 0x1000;
            m.collision() = m.class_collision();
            if constexpr (G::kRestackOnReturn) p.flags() = p.flags() | 4u;
            return;
        }
        if (m.state() == 1) return;
        m.z() = c.floor(m);
        m.state() = 1;
        p.below() = 0;
        p.above() = 0;
        m.draw() = 1;
        m.flags() = (m.flags() & 0xfffe) | G::kFloorFlags;
        m.collision() = m.class_collision();
    }

    // The hit flash, the delay and the armed crate. The other states differ in which
    // hits to accept, how to place a pickup and where to respawn it.
    static bool timed_state(Object m, uint32_t hit, Calls& c) {
        const auto p = Crate<G>::vars(m);
        switch (m.state()) {
        case 2:
            m.timer() = static_cast<uint8_t>(m.timer() - 1);
            if (m.timer() == 0xff) {
                m.hit_index() = 0xff;
                m.state() = 1;
            }
            return true;
        case 4:
            if (c.countdown(m.timer_address())) {
                m.state() = 1;
                m.flags() = m.flags() & 0xfffeu;
            }
            m.hit_index() = 0xff;
            return true;
        case 5: {
            const int second = G::frames(60);
            if (!m.timer()) {
                m.timer() = second * 3 - 1;
                p.saved_colour() = m.colour();
            } else if (m.timer() > G::frames(15) && hit) {
                m.timer() = c.short_fuse();
            }
            if (m.timer() % second == second - 3 || m.timer() == G::frames(13)) c.beep(m);
            if (m.timer() % second > G::frames(40) || m.timer() < G::frames(15)) {
                const auto parts = moby::moby_set_color_hi(m.colour(), 200, 64, 64);
                if constexpr (requires { c.colour_written(m, parts); }) c.colour_written(m, parts);
            } else {
                m.colour() = p.saved_colour();
            }
            if (m.timer() == 1 || c.hero_substate() == 0x16) {
                m.colour() = p.saved_colour();
                c.blow_up(m);
            }
            m.hit_index() = 0xff;
            m.timer() = m.timer() - 1;
            return true;
        }
        default:
            return false;
        }
    }

    static void validate_links(Object m, Calls& c) {
        const auto p = Crate<G>::vars(m);
        if (p.above() && !c.is_crate(p.above(), CrateCheck::Above)) p.above() = 0;
        if (p.below() && !c.is_crate(p.below(), CrateCheck::Below)) p.below() = 0;
    }
    static void settle_if_needed(Object m, Calls& c) {
        if (!(Crate<G>::vars(m).flags() & 1u)) Crate<G>::crate_settle(m, c);
    }
};
} // namespace RAC_PS2_NS::logic

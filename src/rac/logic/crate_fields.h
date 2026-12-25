#pragma once
#include <rac/logic/crate.h>

namespace RAC_PS2_NS::logic {

// The later layouts share the moby record and the path format. The links
// within a crate's variables start at different offsets. See shared-logic.md.
struct CrateFields : moby::ObjectFields {
    static constexpr moby::Field<uint32_t> vars{0x68};
    static constexpr moby::Field<int16_t> kind{0xaa};
    static constexpr moby::Field<uint8_t> hit_index{0xa8};
    static constexpr uint32_t kAngles = 0xf0, kCollision = 0x98;
    static constexpr bool kRestackOnReturn = false;
    static constexpr uint16_t kFloorFlags = 0;
    static constexpr bool kCarryUnknown2c = false;
    static uint16_t pose_count(uint32_t m) { return ee_read<uint16_t>(m + 0xac); }
    static bool has_slot(int k) { return k == 501 || k == 512; }
    static int frames(int n) { return n; }

    struct Path {
        uint32_t ea;
        int32_t count() const { return ee_read<int32_t>(ea); }
        uint32_t word(int i) const { return ee_read<uint32_t>(ea + 0x1c + i * 16); }
        void set_word(int i, uint32_t value) const { ee_write(ea + 0x1c + i * 16, value); }
    };
};
static_assert(CrateFields::kSize == 0x100 && CrateFields::vars.offset == 0x68 && CrateFields::kind.offset == 0xaa);

// The pointers passed to translated code must refer to the original EE frame.
template <class G> struct CrateStack {
    using Object = moby::Moby<G>;
    using Quad = std::array<float, 4>;
    // Four ways to touch an armed crate. The third pointer only counts
    // when the associated halfword is clear.
    static bool touches(Object m, uint32_t hero, uint32_t offset, uint32_t last) {
        const auto a = m.address();
        return ee_read<uint32_t>(hero + offset) == a || ee_read<uint32_t>(hero + offset - 4) == a ||
               (ee_read<uint32_t>(hero + offset + 0xcc) == a && !ee_read<int16_t>(hero + offset + 0xde)) ||
               ee_read<uint32_t>(hero + last) == a;
    }
    static void mark_top(typename Crate<G>::Vars p) {
        auto flags = G::top_flags.at(p.address());
        flags = flags | 1;
    }
    static void ray(Object m, uint32_t base, float dz) {
        auto from = ee_read<Quad>(m.position()), to = from;
        from[2] += dz;
        to[2] = 0.1f;
        ee_write(base, from);
        ee_write(base + 16, to);
    }
    static void top(Object m, uint32_t base) {
        auto v = ee_read<Quad>(m.position());
        v[2] += 0.5f;
        v[3] = 1.0f;
        ee_write(base, v);
    }
    static void blast_record(Object m, uint32_t base) {
        ee_write(base, ee_read<Quad>(m.basis()));
        ee_write(base + 0x10, m.address());
        ee_write(base + 0x1c, 2.0f);
        ee_write(base + 0x20, 0u);
    }
};
} // namespace RAC_PS2_NS::logic

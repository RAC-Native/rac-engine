#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

struct ClassTables {
    uint32_t list, indices, classes, updates;
    uint32_t ids = 0, fallback = 0;
};

// Whole-record writes can require a host-side synchronisation. A game
// that holds the pose key elsewhere supplies the matching setter too.
template <class G> inline void init_pose_key(Moby<G> m, uint32_t key) {
    if constexpr (requires { G::set_pose_key(m.address(), key); })
        G::set_pose_key(m.address(), key);
    else
        ee_write(m.address() + G::kMoves, key);
}

template <class G> inline void init_sequence(Moby<G> m) {
    const auto flags = ObjectFields::flags.at(m.address());
    auto sequence = [&] { return ee_read<uint32_t>(m.class_record() + 0x48); };
    if (ee_read<uint8_t>(sequence() + 0x10) >= 2)
        flags = flags & ~2u;
    if (ee_read<uint8_t>(m.class_record() + 0xc) != 1 || ee_read<uint8_t>(sequence() + 0x10) >= 2)
        return;
    ee_write<uint32_t>(m.address() + G::kAnim + 8, 0);
    if (ee_read<int8_t>(sequence() + 0x11) < 0)
        flags = flags | 0x40;
}

// 24e930 / 305fe0 / 435f98. Some levels map several kinds to a
// placeholder slot. Validate its ID before accepting the class pointer.
template <class G, class Calls> inline void moby_init(Moby<G> m, uint32_t kind, ClassTables tables, Calls& calls) {
    const uint32_t p = m.address(), anim = p + G::kAnim;
    const auto flags = ObjectFields::flags.at(p);
    const auto model = Ref<uint32_t>(p + 0x24);
    const auto update = Ref<uint32_t>(anim + 0x24);
    const auto index = Ref<uint8_t>(p + 0x22);
    static_assert(G::kCells + 6 < G::kMoves && G::kRootOf == G::kAnim + 0x21);
    calls.clear(p, ObjectFields::kSize);
    const auto slot = ee_read<uint8_t>(tables.indices + kind);
    ee_write<uint8_t>(p + 0x23, 0x80);
    index = slot;
    ee_write<uint8_t>(p + G::kCells + 4, 0xff);
    ObjectFields::group.at(p) = 0xff;
    ee_write<uint8_t>(anim + 0x21, 0xff);
    ee_write<uint8_t>(anim + 0x22, 0xff);
    const auto id = uint32_t(int32_t(p - ee_read<uint32_t>(tables.list)) >> 8);
    ee_write<uint16_t>(p + G::kCells + 6, kind);
    m.colour() = 0x0040404000000000ull;
    ObjectFields::unknown_0x36.at(p) = 0x7f80;
    if constexpr (G::kId != 0)
        ee_write(p + G::kId, id);
    init_pose_key(m, id << 16);
    ee_write<uint8_t>(anim + 0x2d, 0xff);
    ee_write<uint8_t>(anim + 0x2e, 0);
    ee_write<uint8_t>(anim + 0x2c, 0xff);
    ee_write<uint32_t>(p + G::kCells, 0x80807f7f);

    auto missing = [&] {
        m.collision() = 0;
        model = 0;
        flags = flags | 5;
    };
    if constexpr (G::kValidateClassId) {
        if (uint32_t(ee_read<int16_t>(tables.ids + 2 * slot)) != kind) {
            missing();
            update = ee_read<uint32_t>(tables.fallback + 4 * index);
            if (!update)
                flags = flags | 2;
            return;
        }
    }
    update = ee_read<uint32_t>(tables.updates + 4 * slot);
    if (!update)
        flags = flags | 2;
    const auto c = ee_read<uint32_t>(tables.classes + 4 * index);
    if constexpr (!G::kValidateClassId) {
        if (!c)
            return missing();
    }
    model = c;
    ee_write<uint8_t>(anim + 0x22, ee_read<uint8_t>(c + 0xe));
    flags = flags | ee_read<uint16_t>(c + 0x44);
    m.collision() = ee_read<uint32_t>(c + 0x10);
    ee_write<float>(anim + 0xc, 1.f);
    ee_write<uint32_t>(p + 0x2c, ee_read<uint32_t>(c + 0x24));
    ee_write<float>(anim + 8, 1.f);
    if (ee_read<uint32_t>(c + 0x40)) {
        flags = flags | 0x10;
        ee_write(p + G::kClassData, ee_read<uint32_t>(c + 0x40));
    }
    if (ee_read<uint8_t>(m.class_record() + 0xf)) {
        ee_write<uint8_t>(anim + 0x2f, 0x18);
        ee_write<uint32_t>(p + G::kAttachments, 0);
        flags = flags | 0x400;
        ee_write<uint32_t>(p + G::kAttachments + 4, 0);
        ee_write<uint8_t>(p + 0xbd, 0);
    }
    if (ee_read<uint8_t>(m.class_record() + 6))
        ee_write<uint8_t>(anim + 0x23, 0x18);
    if (ee_read<uint32_t>(m.class_record() + 0x48)) {
        calls.frames(m);
        init_sequence(m);
    }
    if constexpr (G::kInheritClassFlags) {
        const auto extra = Ref<uint8_t>(p + 0x7e);
        extra = extra | ee_read<uint8_t>(m.class_record() + 0x47);
    }
}

} // namespace RAC_PS2_NS::moby

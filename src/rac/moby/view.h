#pragma once
// Typed fields of a live moby. Each access still goes through the memory journal.
#include <cstdint>
#include <rac/ps2/ee_memory.h>

namespace RAC_PS2_NS::moby {

template <class T> class Ref {
    uint32_t ea_;

public:
    explicit Ref(uint32_t ea) : ea_(ea) {}
    operator T() const { return ee_read<T>(ea_); }
    void operator=(T value) const { ee_write<T>(ea_, value); }
    void operator=(const Ref &other) const { *this = static_cast<T>(other); }
};

template <class T> struct Field {
    uint32_t offset;
    Ref<T> at(uint32_t base) const { return Ref<T>(base + offset); }
};

// The 0x100-byte record, as used by the crate and its collision queries.
// Fields common to all the updates in docs/shared-logic.md.
struct ObjectFields {
    static constexpr uint32_t kSize = 0x100;
    static constexpr Field<uint8_t> state{0x20}, group{0x21}, unknown_0x30{0x30}, slot{0xb0};
    static constexpr Field<uint16_t> flags{0x34}, unknown_0x36{0x36};
    static constexpr Field<float> z{0x18};
};

template <class G> class Moby {
    uint32_t ea_;

public:
    explicit Moby(uint32_t ea) : ea_(ea) {}
    uint32_t address() const { return ea_; }
    uint32_t position() const { return ea_ + 0x10; }
    uint32_t up() const { return ea_ + 0xe0; }
    uint32_t angles() const { return ea_ + G::kAngles; }
    auto x_angle() const { return Ref<float>(angles()); }
    auto y_angle() const { return Ref<float>(angles() + 4); }
    auto z_angle() const { return Ref<float>(angles() + 8); }
    auto z() const { return G::z.at(ea_); }
    auto state() const { return G::state.at(ea_); }
    auto group() const { return G::group.at(ea_); }
    auto flags() const { return G::flags.at(ea_); }
    auto unknown_0x30() const { return G::unknown_0x30.at(ea_); }
    auto unknown_0x36() const { return G::unknown_0x36.at(ea_); }
    auto slot() const { return G::slot.at(ea_); }
    auto kind() const { return G::kind.at(ea_); }
    auto pose_count() const { return G::pose_count(ea_); }
    template <class Vars> Vars vars() const { return Vars(G::vars.at(ea_)); }
};

} // namespace RAC_PS2_NS::moby

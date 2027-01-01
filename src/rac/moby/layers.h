#pragma once
#include <rac/moby/anim_record.h>

namespace RAC_PS2_NS::moby {

struct LayerPool {
    uint32_t records, output;
};
struct Layer {
    uint32_t record, indices, count, previous;
};

// 24f028 / 3069d8 / 436bd8. The small pool uses the slot immediately
// past its end when full. Caller-supplied output instead allows failure.
template <class G> Layer layer_take(Moby<G> m, uint32_t index, LayerPool pool) {
    constexpr Field<uint8_t> busy{4};
    constexpr unsigned size = 0x40;
    uint32_t i = 0;
    while (i < G::kLayerCount && busy.at(pool.records + size * i)) ++i;
    if constexpr (G::kExternalLayerOutput) {
        if (i == G::kLayerCount) return {};
    } else {
        pool.output += i * 0x1500;
    }
    const auto address = pool.records + size * i;
    const AnimationRecord layer(address);
    busy.at(address) = G::kExternalLayerOutput ? 2 : 1;
    ee_write<uint16_t>(address, index);
    layer.output() = pool.output;
    layer.class_record() = m.class_record();
    const auto table = ee_read<uint32_t>(m.class_record() + 0x1c);
    const auto chain = ee_read<uint32_t>(table + 4 + 4 * int16_t(index));
    const auto count = ee_read<uint8_t>(chain + 2);
    layer.count() = count;
    const auto indices = chain + 4 + ee_read<uint8_t>(chain);
    layer.indices() = indices;
    const auto head = Animation<G>(m).layers();
    const uint32_t previous = head;
    ee_write(address + 0x1c, previous);
    head = address;
    return {address, indices, count, previous};
}

// 24f0e8 / 306a98 / 436c90. Even a detached record is cleared. Read
// the slot again after unlinking in case it is itself a link.
template <class G, class Clear> void layer_release(Moby<G> m, uint32_t slot, Clear clear) {
    const auto node = ee_read<uint32_t>(slot);
    if (!node) return;
    auto head = Animation<G>(m).layers();
    uint32_t previous = node;
    if (head == node) {
        head = ee_read<uint32_t>(node + 0x1c);
    } else {
        for (uint32_t p = head;;) {
            previous = p;
            const auto next = ee_read<uint32_t>(p + 0x1c);
            if (!next) break;
            if (next == node) {
                ee_write(p + 0x1c, ee_read<uint32_t>(node + 0x1c));
                break;
            }
            p = next;
        }
    }
    clear(ee_read<uint32_t>(slot), previous);
    ee_write<uint32_t>(slot, 0);
}

struct JointLink {
    uint32_t result, chain, joint;
    bool initialized, linked;
};

// 24f590 / 307048 / 437350. The checked variant sets the busy byte
// even when the class has no such chain. Do not initialize the joint then.
template <class G> JointLink node_link(Moby<G> m, int64_t index, uint32_t node) {
    constexpr Field<uint8_t> busy{1};
    if (const unsigned value = busy.at(node)) return {value, 0, 0, false, false};
    ee_write<uint8_t>(node, index);
    busy.at(node) = 1;
    for (unsigned off = 0x1c; off <= 0x28; off += 4) ee_write(node + off, 1.0f);
    const auto table = ee_read<uint32_t>(m.class_record() + 0x1c);
    if constexpr (G::kCheckChain) {
        if (index >= ee_read<int32_t>(table)) return {0, table, uint8_t(index), true, false};
    }
    const auto chain = ee_read<uint32_t>(table + 4 + 4 * uint8_t(index));
    const auto joint = 0x70000000u + 64u * ee_read<uint8_t>(chain + 4 + ee_read<uint8_t>(chain));
    ee_write(node + 4, joint);
    const auto head = Animation<G>(m).overrides();
    const uint32_t previous = head;
    ee_write(node + 8, previous);
    head = node;
    return {previous, chain, joint, true, true};
}

}  // namespace RAC_PS2_NS::moby

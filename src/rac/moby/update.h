#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// 235668 / 2ec088. The current frame's head between the bounds and
// the fourth word belongs to neither pool. Leave it alone.
inline void moby_lists_swap(int64_t menu, uint32_t selector, uint32_t saved, uint32_t active) {
    const auto current = ee_read<int32_t>(selector);
    if (menu == current) return;
    for (unsigned i = 0; i != 4; ++i) {
        const auto slot = active + (i == 3 ? 16 : 4 * i);
        const auto old = ee_read<uint32_t>(slot);
        ee_write(slot, ee_read<uint32_t>(saved + 4 * i));
        ee_write(saved + 4 * i, old);
    }
    ee_write(selector, current ^ 1);
}

// The setup and frame passes use the same intrusive links. A host with
// native storage overrides next and link together.
template <class Layout> struct UpdateList : Layout {
    static uint32_t next(uint32_t m) { return ee_read<uint32_t>(m + 0x28); }
    static void link(uint32_t m, uint32_t next) { ee_write(m + 0x28, next); }
    static bool skip(uint32_t) { return false; }
    static bool replace(uint32_t) { return false; }
    static void state(int32_t) {}
    static void function(uint32_t) {}
    static void current(uint32_t) {}
};

struct QueueTables {
    uint32_t base, groups, count, output;
};
struct QueueResult {
    uint32_t first = 0, last = 0;
};

// 250768 / 308290 / 438f28. Append ungrouped objects in slot order,
// expand the marked groups, then join the chains in class order.
template <class G, class Visibility>
QueueResult moby_visible_queue(QueueTables t, Visibility& view) {
    constexpr uint32_t scratch = 0x70000000, marks = scratch + G::kGroupMarks;
    constexpr Field<uint8_t> priority{0x22};
    auto clear = [](uint32_t start, uint32_t n) {
        for (uint32_t i = 0; i < n; i += 4) ee_write<uint32_t>(start + i, 0);
    };
    clear(scratch, G::kChainBytes);
    clear(scratch + 0x800, 0x400);
    clear(marks, G::kMarkBytes);
    uint32_t ids = scratch + 0x800;
    auto append = [&](uint32_t m, unsigned flags) {
        const auto slot = scratch + priority.at(m) * 8u;
        if (flags & 0x1000) ids += 2;
        const auto tail = ee_read<uint32_t>(slot + 4);
        ee_write(slot + 4, m);
        if (tail) G::link(tail, m);
        else ee_write(slot, m);
    };
    for (uint32_t m = t.base, index = 0;; m += ObjectFields::kSize, ++index) {
        if constexpr (G::kResetLinks) {
            if (G::next(m)) G::link(m, 0);
        }
        const int8_t state = ObjectFields::state.at(m);
        if (state == -1) break;
        if (state < 0) continue;
        const unsigned flags = ObjectFields::flags.at(m);
        const unsigned distance = ObjectFields::unknown_0x30.at(m);
        const bool hidden = flags & 2;
        if constexpr (requires { view.sample(m, distance, flags); }) view.sample(m, distance, flags);
        if (hidden) {
            if constexpr (G::kResetLinks) {
                ee_write<uint16_t>(ids, index);
                if (ee_read<uint8_t>(m + 0x7e) & 2) ids += 2;
            }
            continue;
        }
        if (!view.visible(m, distance, Moby<G>(m).draw())) continue;
        const int8_t group = ObjectFields::group.at(m);
        if constexpr (requires { view.mark(m, group); }) view.mark(m, group);
        ee_write<uint8_t>(marks + group, 1);
        if (group < 0) {
            ee_write<uint16_t>(ids, index);
            append(m, flags);
        }
    }
    for (uint32_t g = 0; g != t.count; ++g) {
        if (!ee_read<uint8_t>(marks + g)) continue;
        auto list = ee_read<uint32_t>(t.groups + 4 * g);
        int16_t entry = 0;
        while (entry >= 0) {
            entry = ee_read<int16_t>(list);
            list += 2;
            const auto index = entry & 0x7fffu;
            ee_write<uint16_t>(ids, index);  // also left in scratch for skipped members
            const auto m = t.base + index * ObjectFields::kSize;
            const unsigned flags = ObjectFields::flags.at(m);
            if constexpr (requires { view.member(m, flags); }) view.member(m, flags);
            if (int8_t(ObjectFields::state.at(m)) >= 0 && !(G::kExcludeHidden && (flags & 2))) append(m, flags);
        }
    }
    if constexpr (requires { view.finish(ids); }) view.finish(ids);
    for (auto a = scratch + 0x800; a != ids; a += 2, t.output += 4)
        ee_write(t.output, t.base + ee_read<uint16_t>(a) * ObjectFields::kSize);
    ee_write<uint32_t>(t.output, 0);
    QueueResult result;
    for (auto slot = scratch; slot < scratch + G::kChainBytes; slot += 8) {
        const auto head = ee_read<uint32_t>(slot);
        if (!head) continue;
        if (result.last) G::link(result.last, head);
        else result.first = head;
        result.last = ee_read<uint32_t>(slot + 4);
        G::link(result.last, 0);
    }
    return result;
}

// 264848 / 322828 / 45b2b8. Read the callback after animation, and
// reload flags and the next link after callbacks that can change them.
template <class G> void update_chain(uint32_t first, G& calls) {
    for (uint32_t m = first; m; m = calls.next(m)) {
        calls.current(m);
        const int8_t state = ObjectFields::state.at(m);
        calls.state(state);
        if (state < 0 || calls.skip(m)) continue;
        const auto flags = ObjectFields::flags.at(m);
        calls.state(flags & 0x40);
        if (!(flags & 0x40)) calls.animate(m);
        if (!calls.replace(m)) {
            const auto fn = ee_read<uint32_t>(m + G::kUpdate);
            calls.function(fn);
            if (fn && !(G::kCheckHidden && (flags & 2))) calls.update(fn, m);
        }
        calls.state(flags & 4);
        if (!(flags & 4)) calls.place(m);
    }
}

template <class G> void moby_update_visible(uint32_t head, uint32_t first, G& calls) {
    ee_write(head, first);
    update_chain(first, calls);
}

// 264740 / 322720 / 45b1a8. On load visibility is independent of
// the camera. Finish building the list before running any callbacks.
template <class G> void moby_update_pass(uint32_t base, uint32_t output, uint32_t head, G& calls) {
    ee_write<uint32_t>(output, 0);
    ee_write<uint32_t>(head, 0);
    uint32_t last = 0;
    auto m = base;
    for (; ObjectFields::state.at(m) != 0xff; m += ObjectFields::kSize) {
        if (int8_t(ObjectFields::state.at(m)) < 0 || (ObjectFields::flags.at(m) & 2)) continue;
        if (last) calls.link(last, m);
        else ee_write(head, m);
        last = m;
    }
    if (last) calls.link(last, 0);
    if constexpr (requires { calls.ready(m, last); }) calls.ready(m, last);
    update_chain(ee_read<uint32_t>(head), calls);
}

}  // namespace RAC_PS2_NS::moby

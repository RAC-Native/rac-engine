#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// 259830 / 311e38 / 4435e8. The whole word at +8 is tested.
// A missing collision record also leaves the caller's word untouched.
template <class G> inline int32_t moby_coll_flag8(Moby<G> m, uint32_t& word) {
    const uint32_t record = m.collision();
    if (!record) return 0;
    word = ee_read<uint32_t>(record + 8);
    return word != 0;
}

template <class G> inline int32_t moby_coll_flag8(Moby<G> m) {
    uint32_t word;
    return moby_coll_flag8(m, word);
}

}  // namespace RAC_PS2_NS::moby

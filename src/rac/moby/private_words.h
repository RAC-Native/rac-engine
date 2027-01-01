#pragma once
#include <rac/moby/view.h>

namespace RAC_PS2_NS::moby {

// Target, moving platform and hit reaction are separate optional records.
// The first two may guard an unallocated block, in different load orders.
// Without that guard even a zero pointer is an EE address.
enum class PrivateWord : uint32_t { Target = 0, Platform = 8, HitState = 0x10 };
enum class VariablesCheck { None, BeforeFlags, AfterFlags };

// Keep the loaded pointer available for callers that expose the EE register.
template <PrivateWord word, VariablesCheck check = VariablesCheck::None, class G>
uint32_t moby_private_word(Moby<G> m, uint32_t& variables) {
    constexpr Field<uint32_t> block{G::kVariables}, record{static_cast<uint32_t>(word)};
    static_assert(block.offset % 4 == 0 && block.offset + 4 <= ObjectFields::kSize);
    if (!m.address()) return 0;
    if constexpr (check == VariablesCheck::BeforeFlags) {
        variables = block.at(m.address());
        if (!variables) return 0;
    }
    if (!(ObjectFields::flags.at(m.address()) & 0x20)) return 0;
    if constexpr (check != VariablesCheck::BeforeFlags) variables = block.at(m.address());
    if constexpr (check == VariablesCheck::AfterFlags)
        if (!variables) return 0;
    return record.at(variables);
}

template <PrivateWord word, class G> uint32_t moby_private_word(Moby<G> m) {
    uint32_t ignored;
    return moby_private_word<word>(m, ignored);
}

}  // namespace RAC_PS2_NS::moby

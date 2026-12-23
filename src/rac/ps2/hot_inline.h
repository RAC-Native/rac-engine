#pragma once
// rac/ps2/hot_inline.h — the PS2 runtime's hot paths forced inline or not (rac1's runtime/kernel/hot_inline.h): forced with
// RAC_PS2_EE_ACCESSORS 2 (rac1's RAC1_INLINE_HELPERS), else plain inline, the compiler's choice.
#if defined(RAC_PS2_EE_ACCESSORS) && RAC_PS2_EE_ACCESSORS == 2
#define RAC_PS2_HOT_INLINE [[gnu::always_inline]] inline
#define RAC_PS2_COLD_PATH [[gnu::noinline, gnu::cold]]
#else
#define RAC_PS2_HOT_INLINE inline
#define RAC_PS2_COLD_PATH
#endif

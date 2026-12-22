/* tests/script/plugin.c: a mod as WebAssembly for the host test (built by tests/script/CMakeLists.txt with clang). */
#include <rac1_mod_wasm.h>

static char line[64];
static int32_t kills;

static void put_num(char* p, uint32_t v) {
    char tmp[12];
    int n = 0;
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v != 0);
    while (n > 0) *p++ = tmp[--n];
    *p = 0;
}

RAC1_WASM_EXPORT(init) void init(void) { rac1_log("wasm mod loaded"); }

RAC1_WASM_EXPORT(frame) void frame(void) {
    if (rac1_random() % 4 == 0) {
        ++kills;
        rac1_bolts_add(5);
    }
    if (rac1_frame_count() % 30 == 0) {
        const char* s = "bolts ";
        char* p = line;
        while (*s) *p++ = *s++;
        put_num(p, (uint32_t)rac1_bolts());
        rac1_log(line);
    }
}

RAC1_WASM_EXPORT(hud) void hud(void) { rac1_hud_text(10, 20, 0xff00ffffu, "night arena"); }

RAC1_WASM_EXPORT(kills_so_far) int32_t kills_so_far(void) { return kills; }

/* the sandbox's refusals: a pointer past the memory, a string with no end, a trap of its own */
RAC1_WASM_EXPORT(bad_pointer) void bad_pointer(void) { rac1_log((const char*)0x7ffffff0); }
RAC1_WASM_EXPORT(no_end) void no_end(void) {
    extern unsigned char __heap_base;
    unsigned char* p = &__heap_base;
    unsigned long room = (unsigned long)__builtin_wasm_memory_size(0) * 65536ul - (unsigned long)p;
    for (unsigned long i = 0; i < room; ++i) p[i] = 'x';
    rac1_log((const char*)p);
}
/* types the host's call() does not take: refused, not read as i32 */
RAC1_WASM_EXPORT(wide_arg) void wide_arg(int64_t v) { kills += (int32_t)v; }
RAC1_WASM_EXPORT(wide_ret) int64_t wide_ret(void) { return -1; }
RAC1_WASM_EXPORT(crash) void crash(void) { __builtin_trap(); }
/* the time limit's hostile mods: an endless loop (stopped by the step counter, the plugin then off), endless recursion (stopped
   by the interpreter's stack: an ordinary trap) */
RAC1_WASM_EXPORT(spin) void spin(void) {
    volatile int32_t x = 0;
    for (;;) x = x + 1;
}
/* (not a loop the compiler could make of it: the result is no sum; no call through a pointer: wasm3 0.5.0 does not read
   clang's padded table index of call_indirect) */
static uint32_t deeper(uint32_t n) { return n == 0xffffffffu ? 0 : (deeper(n + 1) ^ n) * 3u; }
RAC1_WASM_EXPORT(recurse) int32_t recurse(void) { return (int32_t)deeper((uint32_t)kills); }

/* tests/script/plugin.c: a mod as WebAssembly for the host test (built by tests/script/CMakeLists.txt with clang). */
#include <stdint.h>

#define RAC1_WASM_IMPORT(name) __attribute__((import_module("rac1"), import_name(#name)))
#define RAC1_WASM_EXPORT(name) __attribute__((export_name(#name)))
RAC1_WASM_IMPORT(log) void rac1_log(const char* text);
RAC1_WASM_IMPORT(bolts) int32_t rac1_bolts(void);
RAC1_WASM_IMPORT(bolts_add) void rac1_bolts_add(int32_t n);
RAC1_WASM_IMPORT(hud_text) void rac1_hud_text(int32_t x, int32_t y, uint32_t abgr, const char* text);
RAC1_WASM_IMPORT(random) uint32_t rac1_random(void);
RAC1_WASM_IMPORT(frame_count) uint64_t rac1_frame_count(void);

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

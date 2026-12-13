/* tools/checks/wasm_broken: a mod that goes wrong on its 300th frame, in the way RAC1_MOD_TEST names (arena_acceptance.py wasm) */
#include <rac1_mod.h>
#include <stdio.h>
static const rac1_api* api;
static int frames, how;
static void test(void* u, const char* t, uint64_t f) { (void)u; (void)f; how = t[0]; }
static void frame(void* u) {
    (void)u;
    if (++frames % 100 == 0) { char b[64]; snprintf(b, sizeof b, "frame %d bolts %d", frames, api->bolts()); api->log(b); }
    if (frames != 300) return;
    if (how == 'p') api->hud_text(0, 0, 0, (const char*)0xfffffff0u);
    if (how == 't') __builtin_trap();
    if (how == 'r') api->ov(0x1000);
    if (how == 'l') for (volatile int k = 0;; ++k) {}
}
RAC1_MOD_DECLARE_ABI()
RAC1_MOD_EXPORT int rac1_mod_main(const rac1_api* a, rac1_mod* m) { api = a; m->frame = frame; m->test = test; return 0; }

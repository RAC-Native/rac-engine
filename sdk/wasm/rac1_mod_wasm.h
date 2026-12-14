/* sdk/wasm/rac1_mod_wasm.h: a mod's code as WebAssembly (docs/modding.md, section 5, step M7; a first form).
 * The services are rac1_mod.h's (sdk/profiles), the same names, imported from the module "rac1"; a pointer is an offset in
 * the mod's own memory (the game checks it, never reads past it). The callbacks are exports of the same names as
 * rac1_mod's: init (once, after loading: rac1_mod_main's place), frame, hud. Only a subset so far: the services below.
 * Build (clang, no libc needed):
 *   clang --target=wasm32 -O2 -nostdlib -Wl,--no-entry -Wl,--export=init -Wl,--export=frame -Wl,--export=hud \
 *         -I <sdk>/wasm -o mod.wasm mod.c
 */
#ifndef RAC1_MOD_WASM_H
#define RAC1_MOD_WASM_H

#include <stdint.h>

#define RAC1_WASM_IMPORT(name) __attribute__((import_module("rac1"), import_name(#name)))
#define RAC1_WASM_EXPORT(name) __attribute__((export_name(#name)))

RAC1_WASM_IMPORT(log) void rac1_log(const char* text);                                   /* api->log */
RAC1_WASM_IMPORT(bolts) int32_t rac1_bolts(void);                                        /* api->bolts */
RAC1_WASM_IMPORT(bolts_add) void rac1_bolts_add(int32_t n);                              /* api->bolts_add */
RAC1_WASM_IMPORT(hud_text) void rac1_hud_text(int32_t x, int32_t y, uint32_t abgr, const char* text); /* api->hud_text */
RAC1_WASM_IMPORT(random) uint32_t rac1_random(void);                                     /* api->random */
RAC1_WASM_IMPORT(frame_count) uint64_t rac1_frame_count(void);                           /* api->frame_count */

#endif

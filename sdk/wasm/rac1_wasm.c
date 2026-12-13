/* sdk/wasm/rac1_wasm.c: what turns a mod written for rac1_mod.h into a WebAssembly module (docs/modding.md, section 5).
 * Compile it beside the mod's own sources, which stay as they are: rac1_mod_main gets a table `api` whose services are the
 * module's imports, and the callbacks it fills in are called by the exports below. The mod's side of
 * sdk/wasm/host/rac1_wasm_bridge.cpp: the two must agree.
 *
 *   <sdk>/wasm/build.sh mod.wasm mod.c
 *
 * Not there (a call stops the mod, the log says which): api->ram is NULL, and ov, sw, sh, sb, swf, ee_alloc, call_port and
 * mod_path have no place in a sandbox (the typed services of ABI 20 do what they were for).
 */
#include <rac1_mod.h>

#define RAC1W_IMPORT(name) __attribute__((import_module("rac1"), import_name(#name))) extern
#define RAC1W_EXPORT(name) __attribute__((export_name(#name)))

extern int rac1_mod_main(const rac1_api* api, rac1_mod* mod);
extern unsigned rac1_mod_abi(void);

/* the bridge's own imports */
RAC1W_IMPORT(_refused) void w_refused(const char* name);      /* a service left out: stops the mod */
RAC1W_IMPORT(_args) uint32_t w_args(void* out, uint32_t cap); /* the bytes of the callback being called: their count, copied when they fit */
RAC1W_IMPORT(_give) void w_give(const void* p, uint32_t n);   /* what a save callback gives back */
RAC1W_IMPORT(_abi) uint32_t w_abi(void);                      /* the game's ABI */
RAC1W_IMPORT(class_define) int32_t w_class_define(int32_t index, const char* name, int32_t has_update, int32_t has_hit);
RAC1W_IMPORT(music_track_now) int32_t w_music_track_now(char* out, int32_t cap);

/* -- memory: blocks of 16 << k bytes, freed ones kept by size; the module's memory grows as needed (the game says how far) -- */
typedef struct block { struct block* next; uint32_t kind, pad[2]; } block;  /* (16 bytes: what follows is aligned to 16) */
static block* g_free[28];
extern unsigned char __heap_base;
static uint32_t g_top;

void* rac1_wasm_alloc(uint32_t n) {
    uint32_t k = 0;
    while (k < 27 && (16u << k) < n) ++k;
    if ((16u << k) < n) return 0;
    block* b = g_free[k];
    if (b) {
        g_free[k] = b->next;
        return b + 1;
    }
    const uint32_t need = (uint32_t)sizeof(block) + (16u << k);
    if (g_top == 0) g_top = ((uint32_t)(uintptr_t)&__heap_base + 15u) & ~15u;
    const uint32_t have = (uint32_t)__builtin_wasm_memory_size(0) * 65536u;
    if (need > 0x7fffffffu - g_top) return 0;
    if (g_top + need > have) {
        const uint32_t pages = (g_top + need - have + 65535u) / 65536u;
        if (__builtin_wasm_memory_grow(0, pages) == (__SIZE_TYPE__)-1) return 0;
    }
    b = (block*)(uintptr_t)g_top;
    g_top += need;
    b->kind = k;
    return b + 1;
}

uint32_t rac1_wasm_size(const void* p) { return 16u << ((const block*)p - 1)->kind; }

void rac1_wasm_free(void* p) {
    if (!p) return;
    block* b = (block*)p - 1;
    b->next = g_free[b->kind];
    g_free[b->kind] = b;
}

static void* must_alloc(uint32_t n) {
    void* p = rac1_wasm_alloc(n);
    if (!p) w_refused("more memory than a mod may have");
    return p;
}

/* -- the objects' state (api->object_state): the mod's own memory, by the object's handle -- */
typedef struct state { struct state* next; uint32_t obj, pad[2]; } state;
static state* g_states[256];

static void state_new(uint32_t obj, uint32_t size) {
    if (size == 0) return;
    if (size > 0x4000000u) w_refused("more memory than a mod may have");
    state* s = (state*)must_alloc((uint32_t)sizeof(state) + size);
    unsigned char* p = (unsigned char*)(s + 1);
    for (uint32_t k = 0; k < size; ++k) p[k] = 0;
    s->obj = obj;
    s->next = g_states[obj & 255u];
    g_states[obj & 255u] = s;
}

static void state_drop(uint32_t obj) {
    for (state** at = &g_states[obj & 255u]; *at; at = &(*at)->next)
        if ((*at)->obj == obj) {
            state* s = *at;
            *at = s->next;
            rac1_wasm_free(s);
            return;
        }
}

static void* my_object_state(uint32_t obj) {
    for (state* s = g_states[obj & 255u]; s; s = s->next)
        if (s->obj == obj) return s + 1;
    return 0;
}

/* -- the classes -- */
#define MAX_CLASSES 64
static rac1_class_def g_class[MAX_CLASSES];
static int32_t g_classes;

static int my_class_define(const rac1_class_def* def) {
    if (!def || !def->name || g_classes >= MAX_CLASSES) return 0;
    const uint32_t size = def->size != 0 && def->size < sizeof(rac1_class_def) ? def->size : (uint32_t)sizeof(rac1_class_def);
    rac1_class_def* d = &g_class[g_classes];
    for (uint32_t k = 0; k < sizeof *d; ++k) ((unsigned char*)d)[k] = k < size ? ((const unsigned char*)def)[k] : 0;
    if (!w_class_define(g_classes, def->name, d->update != 0, d->hit != 0)) return 0;
    ++g_classes;
    return 1;
}

static const char* my_music_track_now(void) {
    static char name[256];
    return w_music_track_now(name, (int32_t)sizeof name) ? name : 0;
}

#include "rac1_wasm_imports.inc"

/* -- the callbacks: what a callback's pointers name comes as bytes (_args) read before the mod's code runs, in a block of its
      own, so a callback called from inside another keeps its own. A pointer field holds an offset in them, 0: NULL -- */
static rac1_api g_api;
static rac1_mod g_mod;

static unsigned char* args_take(uint32_t* size) {
    const uint32_t n = w_args(0, 0);
    unsigned char* p = (unsigned char*)must_alloc(n ? n : 1);
    w_args(p, n);
    if (size) *size = n;
    return p;
}
static const char* at(const unsigned char* b, const char* offset) { return offset ? (const char*)b + (uint32_t)(uintptr_t)offset : 0; }
static const char* text_at(const unsigned char* b, uint32_t word) {
    const uint32_t o = ((const uint32_t*)(const void*)b)[word];
    return o ? (const char*)b + o : 0;
}

/* rac1_mod_main; 0 done. What it filled in is told by rac1w_has */
RAC1W_EXPORT(rac1w_abi) uint32_t rac1w_abi(void) { return rac1_mod_abi(); }
RAC1W_EXPORT(rac1w_main) int32_t rac1w_main(void) {
    g_api.abi = w_abi();
    g_api.size = sizeof g_api;
    services_fill(&g_api);
    g_mod.size = sizeof g_mod;
    return rac1_mod_main(&g_api, &g_mod);
}

/* 1 when the mod has the callback `k` (the order of rac1_mod's fields, level_start 0) */
#define CALLBACKS(X) X(level_start) X(level_end) X(frame) X(hud) X(camera) X(object_update) X(new_game) X(save) X(load) X(test) \
    X(shutdown) X(trigger) X(respawn) X(session_save) X(session_load) X(section_leave) X(section_enter) X(rail) X(boss)
enum {
#define X(name) CB_##name,
    CALLBACKS(X)
#undef X
    CB_COUNT
};
_Static_assert(sizeof(rac1_mod) == 8 + 4 * CB_COUNT, "every callback of rac1_mod is in CALLBACKS");
RAC1W_EXPORT(rac1w_has) int32_t rac1w_has(int32_t k) {
    switch (k) {
#define X(name) case CB_##name: return g_mod.name != 0;
        CALLBACKS(X)
#undef X
    }
    return 0;
}

RAC1W_EXPORT(rac1w_level_start) void rac1w_level_start(void) {
    unsigned char* b = args_take(0);
    rac1_level_info* l = (rac1_level_info*)(void*)b;
    l->level_id = at(b, l->level_id);
    g_mod.level_start(g_mod.user, l);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_level_end) void rac1w_level_end(void) { g_mod.level_end(g_mod.user); }
RAC1W_EXPORT(rac1w_frame) void rac1w_frame(void) { g_mod.frame(g_mod.user); }
RAC1W_EXPORT(rac1w_hud) void rac1w_hud(void) { g_mod.hud(g_mod.user); }
RAC1W_EXPORT(rac1w_camera) void rac1w_camera(void) { g_mod.camera(g_mod.user); }
RAC1W_EXPORT(rac1w_object_update) int32_t rac1w_object_update(uint32_t moby, int32_t uid, int32_t cls) {
    return g_mod.object_update(g_mod.user, moby, uid, cls);
}
RAC1W_EXPORT(rac1w_new_game) void rac1w_new_game(void) { g_mod.new_game(g_mod.user); }
static void give(uint32_t (*save)(void*, uint8_t*, uint32_t), uint32_t cap) {
    uint8_t* b = (uint8_t*)must_alloc(cap ? cap : 1);
    const uint32_t n = save(g_mod.user, b, cap);
    if (n) w_give(b, n);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_save) void rac1w_save(uint32_t cap) { give(g_mod.save, cap); }
RAC1W_EXPORT(rac1w_session_save) void rac1w_session_save(uint32_t cap) { give(g_mod.session_save, cap); }
static void take(void (*load)(void*, const uint8_t*, uint32_t), int32_t some) {
    uint32_t n = 0;
    uint8_t* b = some ? args_take(&n) : 0;
    load(g_mod.user, b, n);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_load) void rac1w_load(int32_t some) { take(g_mod.load, some); }
RAC1W_EXPORT(rac1w_session_load) void rac1w_session_load(int32_t some) { take(g_mod.session_load, some); }
RAC1W_EXPORT(rac1w_test) void rac1w_test(uint64_t frame) {
    unsigned char* b = args_take(0);
    g_mod.test(g_mod.user, text_at(b, 0), frame);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_shutdown) void rac1w_shutdown(void) { g_mod.shutdown(g_mod.user); }
RAC1W_EXPORT(rac1w_trigger) void rac1w_trigger(int32_t index, int32_t inside) {
    unsigned char* b = args_take(0);
    g_mod.trigger(g_mod.user, index, text_at(b, 0), inside);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_respawn) void rac1w_respawn(void) {
    unsigned char* b = args_take(0);
    rac1_respawn* r = (rac1_respawn*)(void*)b;
    r->checkpoint = at(b, r->checkpoint);
    g_mod.respawn(g_mod.user, r);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_section_leave) void rac1w_section_leave(void) {
    unsigned char* b = args_take(0);
    g_mod.section_leave(g_mod.user, text_at(b, 0));
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_section_enter) void rac1w_section_enter(void) {
    unsigned char* b = args_take(0);
    g_mod.section_enter(g_mod.user, text_at(b, 0), text_at(b, 1));
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_rail) void rac1w_rail(int32_t rail, int32_t event) {
    unsigned char* b = args_take(0);
    g_mod.rail(g_mod.user, rail, text_at(b, 0), event);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_boss) void rac1w_boss(int32_t cls, uint32_t obj, int32_t event) {
    unsigned char* b = args_take(0);
    g_mod.boss(g_mod.user, text_at(b, 0), cls, obj, event);
    rac1_wasm_free(b);
}

/* a class's: `k` its number (class_define's) */
RAC1W_EXPORT(rac1w_class_spawn) void rac1w_class_spawn(int32_t k, uint32_t obj) {
    unsigned char* b = args_take(0);
    rac1_spawn* s = (rac1_spawn*)(void*)b;
    s->params = at(b, s->params);
    state_new(obj, g_class[k].state_size);
    if (g_class[k].spawn) g_class[k].spawn(g_class[k].user, obj, s);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_class_update) void rac1w_class_update(int32_t k, uint32_t obj) { g_class[k].update(g_class[k].user, obj); }
RAC1W_EXPORT(rac1w_class_hit) void rac1w_class_hit(int32_t k, uint32_t obj) {
    unsigned char* b = args_take(0);
    g_class[k].hit(g_class[k].user, obj, (const rac1_hit*)(const void*)b);
    rac1_wasm_free(b);
}
RAC1W_EXPORT(rac1w_class_remove) void rac1w_class_remove(int32_t k, uint32_t obj) {
    if (g_class[k].remove) g_class[k].remove(g_class[k].user, obj);
    state_drop(obj);
}

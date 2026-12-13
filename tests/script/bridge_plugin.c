/* tests/script/bridge_plugin.c: a mod written for rac1_mod.h alone, compiled with sdk/wasm (bridge_test.cpp says what it checks). */
#include <rac1_mod.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static const rac1_api* api;
static char line[4096];
static void say(const char* f, ...) __attribute__((format(printf, 1, 2)));
static void say(const char* f, ...) {
    char b[1024];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    api->log(b);
}

/* -- each service once: what it passes told first ("want ..."), then the call, then what came back checked -- */
static void add(const char* t) { strncat(line, t, sizeof line - strlen(line) - 1); }
static void begin(const char* name) { snprintf(line, sizeof line, "want %s", name); }
static void word(uint32_t v) {
    char b[16];
    snprintf(b, sizeof b, " %08x", v);
    add(b);
}
static void value(uint32_t v) { word(v); }
static void valuef(float f) {
    uint32_t v;
    memcpy(&v, &f, 4);
    word(v);
}
static void text(const char* s) {
    add(" ");
    add(s ? s : "null");
}
static void words(const void* p, int n, uint32_t each) {
    if (!p) { add(" null"); return; }
    for (int k = 0; k < n; ++k) {
        uint32_t v = 0;
        memcpy(&v, (const char*)p + (uint32_t)k * each, each);
        word(v);
    }
}
static void tell(void) { api->log(line); }
static void seed(void* p, uint32_t size, int from) {
    if (size % 4) { memset(p, 1, size); return; }
    for (uint32_t k = 0; k < size / 4; ++k) {
        const float f = (float)from + 0.5f * (float)k;
        memcpy((char*)p + 4 * k, &f, 4);
    }
}
static int g_wrong;
static void wrong(const char* name, const char* what) {
    ++g_wrong;
    say("WRONG %s: %s", name, what);
}
static void filled(const char* name, const void* p, int n, uint32_t each, int is_struct) {
    if (is_struct) each = 4;
    for (int k = is_struct; k < n; ++k) {
        uint32_t v = 0;
        memcpy(&v, (const char*)p + (uint32_t)k * each, each);
        if (v != (each == 1 ? (uint32_t)('A' + k % 26) : 0x40000000u + (uint32_t)k)) { wrong(name, "what it gave back"); return; }
    }
}
#define MOD
#include "rac1_services_test.inc"

/* -- the classes, the callbacks -- */
typedef struct { int32_t spawned, updates; float yaw; char params[32]; } thing;
static void* grown[64];
static int32_t depth, hits;

static void thing_spawn(void* user, uint32_t obj, const rac1_spawn* s) {
    thing* t = (thing*)api->object_state(obj);
    const float pos[3] = {s->pos[0] + 1, s->pos[1], s->pos[2]};
    if (t->spawned || t->updates) wrong("object_state", "not zeroed");
    t->spawned = 1;
    /* memory grown in a nested callback, then a spawn inside the spawn: the outer one's struct must be as it was */
    if (depth < 3) {
        grown[depth] = malloc(300000);
        memset(grown[depth], 0x55, 300000);
        ++depth;
        const uint32_t in = api->object_spawn(5, pos, s->yaw + 1);
        --depth;
        say("inner %u", in);
    }
    t = (thing*)api->object_state(obj);
    t->yaw = s->yaw;
    snprintf(t->params, sizeof t->params, "%s", s->params ? s->params : "(none)");
    say("spawn %s obj %u size %u at %.2f %.2f %.2f yaw %.2f params %s placed %d index %d", (const char*)user, obj, s->size, (double)s->pos[0], (double)s->pos[1],
        (double)s->pos[2], (double)s->yaw, t->params, s->placed, s->index);
}
static void thing_update(void* user, uint32_t obj) {
    (void)user;
    ++((thing*)api->object_state(obj))->updates;
}
static void thing_hit(void* user, uint32_t obj, const rac1_hit* h) {
    (void)user;
    if (h->kinds == 0xdeadu) __builtin_trap();
    ++hits;
    say("hit %u from %u kinds %x strength %.2f point %.2f dir %.2f", obj, h->from, h->kinds, (double)h->strength, (double)h->point[2], (double)h->dir[2]);
}
static void thing_remove(void* user, uint32_t obj) {
    const thing* t = (const thing*)api->object_state(obj);
    say("remove %s obj %u updates %d params %s", (const char*)user, obj, t->updates, t->params);
}

static void level_start(void* u, const rac1_level_info* l) { say("level_start %s: %d %d '%s' %d %d", (const char*)u, l->level, l->slot, l->level_id, l->mine, l->objects); }
static void level_end(void* u) { say("level_end %s", (const char*)u); }
static int object_update(void* u, uint32_t moby, int32_t uid, int32_t cls) { (void)u; return moby == 0x1234560u && uid == 7 && cls == -3 ? 1 : 0; }
static uint32_t save(void* u, uint8_t* b, uint32_t cap) {
    (void)u;
    for (uint32_t k = 0; k < cap; ++k) b[k] = (uint8_t)(k * 7);
    return cap;
}
static void load(void* u, const uint8_t* d, uint32_t n) {
    (void)u;
    uint32_t sum = 0;
    for (uint32_t k = 0; k < n; ++k) sum = sum * 31 + d[k];
    say("load %s %u %08x", d ? "bytes" : "none", n, sum);
}
static uint32_t session_save(void* u, uint8_t* b, uint32_t cap) { (void)u; (void)b; (void)cap; return 0; }
static void trigger(void* u, int32_t i, const char* n, int32_t in) { (void)u; say("trigger %d %s %d", i, n, in); }
static void respawn(void* u, const rac1_respawn* r) {
    (void)u;
    say("respawn %u %u %s %.2f %.2f", r->size, r->count, r->checkpoint ? r->checkpoint : "(none)", (double)r->pos[1], (double)r->yaw);
}
static void section_enter(void* u, const char* n, const char* e) { (void)u; say("section_enter %s '%s'", n, e); }
static void rail(void* u, int32_t r, const char* n, int32_t e) { (void)u; say("rail %d %s %d", r, n, e); }
static void boss(void* u, const char* n, int32_t c, uint32_t o, int32_t e) { (void)u; say("boss %s %d %u %d", n, c, o, e); }
static void say_line(const char* s) { say("libc %s", s); }
#include "libc_cases.inc"

static int32_t twice(int32_t n) { return n < 0 ? n : twice(n + 1) + api->bolts(); }
static void test(void* u, const char* what, uint64_t frame) {
    (void)u;
    static float v[3] = {1, 2, 3};
    float* const far = (float*)(uintptr_t)0xfffffff8u;
    if (strcmp(what, "all") == 0 || strcmp(what, "null") == 0) {
        const int null = what[0] == 'n';
        for (unsigned k = 0; k < sizeof kCalls / sizeof *kCalls; ++k) kCalls[k](null);
        say("%s: %u calls, %d wrong, frame %llu", what, (unsigned)(sizeof kCalls / sizeof *kCalls), g_wrong, (unsigned long long)frame);
    } else if (strcmp(what, "libc") == 0) libc_cases(say_line);
    else if (strcmp(what, "endless") == 0) { for (volatile int k = 0;; ++k) {} }
    else if (strcmp(what, "deep") == 0) say("%d", twice(0));
    else if (strcmp(what, "long") == 0) { volatile int k = 0; while (k < 1000000) ++k; say("counted %d", k); }
    else if (strcmp(what, "track") == 0) {
        const char* t = api->music_track_now();
        say("track %s", t ? t : "(none)");
    } else if (strcmp(what, "in") == 0) api->smoke(v, far, 1);
    else if (strcmp(what, "out") == 0) api->camera_position(far);
    else if (strcmp(what, "count") == 0) api->objects_near(v, 1, (uint32_t*)v, 0x7fffffff);
    else if (strcmp(what, "string") == 0) api->hud_text(0, 0, 0, (const char*)far);
    else if (strcmp(what, "struct") == 0) api->camera_set((const rac1_camera*)far);
    else if (strcmp(what, "no null") == 0) api->smoke(0, v, 1);
    else if (strcmp(what, "raw") == 0) say("%u", api->ov(0x1000));
    else if (strcmp(what, "path") == 0) { char b[64]; api->mod_path("x", b, sizeof b); }
    else if (strcmp(what, "memory") == 0) { for (int k = 0; k < 1000; ++k) if (!malloc(1 << 20)) { say("refused after %d MB", k); return; } say("never refused"); }
    else if (strcmp(what, "minus") == 0) say("near %d", api->objects_near(v, 1, 0, -5));
    else if (strcmp(what, "nested") == 0) { api->object_spawn(99, v, 0); say("NOT REACHED"); }
}

static void frame_(void* u) { say("frame %s", (const char*)u); }
static void hud(void* u) { say("hud %s", (const char*)u); }
static void camera(void* u) { say("camera %s", (const char*)u); }
static void new_game(void* u) { say("new_game %s", (const char*)u); }
static void shutdown_(void* u) { say("shutdown %s", (const char*)u); }
static void section_leave(void* u, const char* n) { say("section_leave %s %s", (const char*)u, n); }

RAC1_MOD_DECLARE_ABI()
RAC1_MOD_EXPORT int rac1_mod_main(const rac1_api* a, rac1_mod* m) {
    api = a;
    static char a_name[] = "A", b_name[] = "B", user[] = "mod";
    const rac1_class_def da = {sizeof da, "crate", sizeof(thing), a_name, thing_spawn, thing_update, thing_hit, thing_remove};
    const rac1_class_def db = {sizeof db, "plain", 0, b_name, 0, 0, 0, 0};
    say("main abi %u size %u class %d %d ram %d", api->abi, (unsigned)(api->size == sizeof *api), api->class_define(&da), api->class_define(&db), api->ram != 0);
    m->user = user;
    m->level_start = level_start;
    m->level_end = level_end;
    m->object_update = object_update;
    m->save = save;
    m->load = load;
    m->session_save = session_save;
    m->test = test;
    m->trigger = trigger;
    m->respawn = respawn;
    m->section_enter = section_enter;
    m->rail = rail;
    m->boss = boss;
    if (a->abi > RAC1_MOD_ABI) {  /* (the test's newer game: the callbacks it checks unset on the first) */
        m->frame = frame_;
        m->hud = hud;
        m->camera = camera;
        m->new_game = new_game;
        m->shutdown = shutdown_;
        m->session_load = load;
        m->section_leave = section_leave;
    }
    return 0;
}

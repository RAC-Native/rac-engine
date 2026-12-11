/* The engine's SDK parity probe (docs/modding.md, "SDK parity"; tools/checks/arena_acceptance.py parity): every ABI 19
   service and callback that Daino's Arena does not use, called once harmlessly in the level it starts in, each result
   logged as "probe: ...". Run on rac1 built with two engines, the logs and the traces must be the same. */
#include "rac1_mod.h"
#include <stdio.h>
#include <string.h>

RAC1_MOD_DECLARE_ABI()

static const rac1_api* api;
static int frames, started, cam_calls, upd_calls, trig_calls;

static void say(const char* what, long long v) {
    char b[160];
    snprintf(b, sizeof b, "probe: %s = %lld", what, v);
    api->log(b);
}
static void sayf(const char* what, float v) {
    char b[160];
    snprintf(b, sizeof b, "probe: %s = %.4f", what, (double)v);
    api->log(b);
}

static void level_start(void* user, const rac1_level_info* l) {
    (void)user;
    started = 1;
    frames = 0;
    say("level_start level", l->level);
    char p[256];
    say("mod_path ok", api->mod_path("mod.json", p, sizeof p) > 0);
    say("replaying", api->replaying());
    say("ee_alloc nonzero", api->ee_alloc(16) != 0);
    const uint32_t hero = api->hero();
    say("moby_by_uid(-12345)", api->moby_by_uid(-12345));
    say("object_of_moby(hero)", api->object_of_moby(hero));
    float from[3], to[3], hit[3] = {0, 0, 0};
    from[0] = rac1_lwf(api, hero + 0x10); from[1] = rac1_lwf(api, hero + 0x14); from[2] = rac1_lwf(api, hero + 0x18) + 2.0f;
    to[0] = from[0]; to[1] = from[1]; to[2] = from[2] - 50.0f;
    say("collide_line down", api->collide_line(from, to, hit));
    sayf("collide_line z", hit[2]);
    uint32_t near[16];
    say("objects_near(hero,50)", api->objects_near(from, 50.0f, near, 16));
    say("path_find(nope)", api->path_find("probe-none"));
    say("object_path_at(0)*1000", (long long)(api->object_path_at(0) * 1000.0f));
    say("object_follow_path(0)", api->object_follow_path(0, 0, 0.0f, RAC1_PATH_ONCE));
    say("object_bind(0)", api->object_bind(0, "probe", 0));
    say("group_create(0)", api->group_create(0, NULL, 0));
    char slots[64];
    say("object_slots(0)", api->object_slots(0, slots, sizeof slots));
    float cp[3] = {0, 0, 0}, yaw = 0;
    char cpn[32] = "";
    say("checkpoint_get", api->checkpoint_get(cp, &yaw, cpn, sizeof cpn));
    say("respawn_policy(-1)", api->respawn_policy(-1));
    say("section_ready(nope)", api->section_ready("probe-none"));
    say("section_load(nope)", api->section_load("probe-none"));
    say("section_unload(nope)", api->section_unload("probe-none"));
    say("section_policy(nope,-1)", api->section_policy("probe-none", -1));
    say("section_reset(nope)", api->section_reset("probe-none"));
    say("boss_set(0)", api->boss_set(0));
    say("boss_beaten(nope)", api->boss_beaten("probe-none"));
    say("hero_build_now", api->hero_build_now());
    const char* mt = api->music_track_now();
    say("music_track_now set", mt != NULL);
    say("rail_speed(-1)", api->rail_speed(-1, 1.0f));
    say("item_visit(-1)", api->item_visit(-1, 0));
    say("call_port(0)", api->call_port(0, 0));
    say("sound(-1)", api->sound(-1, 0));
    /* a link word read and written back as it was */
    const uint32_t link = api->moby_link(hero, 0);
    api->moby_set_link(hero, 0, link);
    say("moby_link kept", api->moby_link(hero, 0) == link);
    /* a halfword written back as it was */
    const uint16_t h = rac1_lh(api, hero + 0xa6);
    api->sh(hero + 0xa6, h);
    say("sh kept", rac1_lh(api, hero + 0xa6) == h);
    /* a hazard far below the level, then removed */
    rac1_hazard hz;
    memset(&hz, 0, sizeof hz);
    hz.size = sizeof hz;
    hz.shape = RAC1_HAZARD_BOX;
    hz.lo[0] = hz.lo[1] = -9000.0f; hz.lo[2] = -9000.0f;
    hz.hi[0] = hz.hi[1] = -8999.0f; hz.hi[2] = -8999.0f;
    const int32_t hid = api->hazard_add(&hz);
    say("hazard_add", hid);
    say("hazard_set off", api->hazard_set(hid, 0));
    say("hazard_set remove", api->hazard_set(hid, -1));
}

static void frame(void* user) {
    (void)user;
    if (!started) return;
    ++frames;
    if (frames == 30) say("pad_held", api->pad_held());
    if (frames == 60) {
        /* a moby of the hero's class spawned far below, then removed */
        const uint32_t m = api->moby_spawn(-1);
        say("moby_spawn(-1)", m);
        if (m) api->moby_remove(m);
        say("camera_release(0)", api->camera_release(0));
        /* the current checkpoint set again as it is (in a session; outside one there is none: 0) */
        float cp[3] = {0, 0, 0}, yaw = 0;
        char cpn[32] = "";
        if (api->checkpoint_get(cp, &yaw, cpn, sizeof cpn) >= 0) say("checkpoint_at (the same)", api->checkpoint_at(cp, yaw, cpn));
        say("music(-1) called", (api->music(-1), 1));
    }
    if (frames == 120) {
        say("camera callbacks so far", cam_calls);
        say("object_update callbacks so far", upd_calls);
        say("trigger callbacks so far", trig_calls);
    }
}

static void hud(void* user) {
    (void)user;
    if (started && frames < 600) api->hud_text(8, 8, 0x80ffffffu, "probe");
}
static void camera(void* user) { (void)user; ++cam_calls; }
static int object_update(void* user, uint32_t moby, int32_t uid, int32_t cls) {
    (void)user; (void)moby; (void)uid; (void)cls;
    ++upd_calls;
    return 0;
}
static void trigger(void* user, int32_t index, const char* name, int32_t inside) {
    (void)user; (void)index; (void)name; (void)inside;
    ++trig_calls;
}
static uint32_t session_save(void* user, uint8_t* buf, uint32_t cap) { (void)user; (void)buf; (void)cap; return 0; }
static void session_load(void* user, const uint8_t* d, uint32_t n) { (void)user; (void)d; say("session_load bytes", n); }
static void shutdown_cb(void* user) { (void)user; say("shutdown after frames", frames); }

RAC1_MOD_EXPORT int rac1_mod_main(const rac1_api* game, rac1_mod* mod) {
    if (game->abi < 19) return 1;
    api = game;
    mod->size = sizeof(rac1_mod);
    mod->level_start = level_start;
    mod->frame = frame;
    mod->hud = hud;
    mod->camera = camera;
    mod->object_update = object_update;
    mod->trigger = trigger;
    mod->session_save = session_save;
    mod->session_load = session_load;
    mod->shutdown = shutdown_cb;
    say("main: an ABI of 19 or later", game->abi >= 19);  /* (not the number: a newer game passes the same) */
    return 0;
}

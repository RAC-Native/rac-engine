/* Written by tools/sdk/wasm_bindings.py from sdk/profiles/rac1_mod.h: do not edit. The test's stand-in services (GAME) and a mod's call of each (MOD). */

#ifdef GAME
void g_log(const char* text) {
    T t("log");
    t.text(text);
}
int g_replaying(void) {
    T t("replaying");
    return static_cast<int>(7008);
}
uint32_t g_moby_by_uid(int32_t uid) {
    T t("moby_by_uid");
    t.value(uid);
    return static_cast<uint32_t>(7009);
}
uint32_t g_moby_spawn(int32_t cls) {
    T t("moby_spawn");
    t.value(cls);
    return static_cast<uint32_t>(7010);
}
void g_moby_remove(uint32_t moby) {
    T t("moby_remove");
    t.value(moby);
}
void g_moby_moved(uint32_t moby) {
    T t("moby_moved");
    t.value(moby);
}
uint32_t g_moby_link(uint32_t moby, uint32_t pvar_offset) {
    T t("moby_link");
    t.value(moby);
    t.value(pvar_offset);
    return static_cast<uint32_t>(7013);
}
void g_moby_set_link(uint32_t moby, uint32_t pvar_offset, uint32_t other) {
    T t("moby_set_link");
    t.value(moby);
    t.value(pvar_offset);
    t.value(other);
}
int g_collide_line(const float from[3], const float to[3], float hit[3]) {
    T t("collide_line");
    t.words(from, 3);
    t.words(to, 3);
    t.fill(hit, 3);
    return static_cast<int>(7015);
}
uint32_t g_hero(void) {
    T t("hero");
    return static_cast<uint32_t>(7016);
}
void g_hero_place(const float pos[3], float yaw) {
    T t("hero_place");
    t.words(pos, 3);
    t.value(yaw);
}
int32_t g_bolts(void) {
    T t("bolts");
    return static_cast<int32_t>(7018);
}
void g_bolts_add(int32_t n) {
    T t("bolts_add");
    t.value(n);
}
int32_t g_health(void) {
    T t("health");
    return static_cast<int32_t>(7020);
}
int32_t g_sound(int32_t index, uint32_t moby) {
    T t("sound");
    t.value(index);
    t.value(moby);
    return static_cast<int32_t>(7021);
}
void g_music(int32_t track) {
    T t("music");
    t.value(track);
}
void g_smoke(const float pos[3], const float vel[3], float size) {
    T t("smoke");
    t.words(pos, 3);
    t.words(vel, 3);
    t.value(size);
}
void g_hud_text(int32_t x, int32_t y, uint32_t abgr, const char* text) {
    T t("hud_text");
    t.value(x);
    t.value(y);
    t.value(abgr);
    t.text(text);
}
void g_camera_position(float out[3]) {
    T t("camera_position");
    t.fill(out, 3);
}
uint32_t g_pad_held(void) {
    T t("pad_held");
    return static_cast<uint32_t>(7026);
}
uint32_t g_pad_pressed(void) {
    T t("pad_pressed");
    return static_cast<uint32_t>(7027);
}
uint32_t g_random(void) {
    T t("random");
    return static_cast<uint32_t>(7028);
}
int32_t g_class_find(const char* name) {
    T t("class_find");
    t.text(name);
    return static_cast<int32_t>(7031);
}
uint32_t g_object_spawn(int32_t cls, const float pos[3], float yaw) {
    T t("object_spawn");
    t.value(cls);
    t.words(pos, 3);
    t.value(yaw);
    return static_cast<uint32_t>(7032);
}
void g_object_remove(uint32_t obj) {
    T t("object_remove");
    t.value(obj);
}
uint32_t g_object_moby(uint32_t obj) {
    T t("object_moby");
    t.value(obj);
    return static_cast<uint32_t>(7034);
}
uint32_t g_object_of_moby(uint32_t moby) {
    T t("object_of_moby");
    t.value(moby);
    return static_cast<uint32_t>(7035);
}
int32_t g_object_class(uint32_t obj) {
    T t("object_class");
    t.value(obj);
    return static_cast<int32_t>(7036);
}
int g_object_param(uint32_t obj, const char* key, char* out, size_t cap) {
    T t("object_param");
    t.value(obj);
    t.text(key);
    t.fill(out, 1 * static_cast<int>(cap));
    t.value(cap);
    return static_cast<int>(7038);
}
uint32_t g_object_named(const char* name) {
    T t("object_named");
    t.text(name);
    return static_cast<uint32_t>(7039);
}
void g_object_place(uint32_t obj, const float pos[3], const float rot[3], float scale) {
    T t("object_place");
    t.value(obj);
    t.words(pos, 3);
    t.words(rot, 3);
    t.value(scale);
}
void g_object_show(uint32_t obj, int on) {
    T t("object_show");
    t.value(obj);
    t.value(on);
}
void g_object_solid(uint32_t obj, int on) {
    T t("object_solid");
    t.value(obj);
    t.value(on);
}
int32_t g_object_count(void) {
    T t("object_count");
    return static_cast<int32_t>(7043);
}
uint32_t g_object_at(int32_t i) {
    T t("object_at");
    t.value(i);
    return static_cast<uint32_t>(7044);
}
int g_collide_ray(const float from[3], const float to[3], uint32_t ignore, uint32_t flags, rac1_ray_hit* out) {
    T t("collide_ray");
    t.words(from, 3);
    t.words(to, 3);
    t.value(ignore);
    t.value(flags);
    t.words(out, 9);
    t.fill_struct(out, 9);
    return static_cast<int>(7045);
}
int32_t g_objects_near(const float pos[3], float radius, uint32_t* out, int32_t max) {
    T t("objects_near");
    t.words(pos, 3);
    t.value(radius);
    t.fill(out, 1 * static_cast<int>(max));
    t.value(max);
    return static_cast<int32_t>(7046);
}
int32_t g_mobys_near(const float pos[3], float radius, int32_t cls, uint32_t* out, int32_t max) {
    T t("mobys_near");
    t.words(pos, 3);
    t.value(radius);
    t.value(cls);
    t.fill(out, 1 * static_cast<int>(max));
    t.value(max);
    return static_cast<int32_t>(7047);
}
int g_hero_damage(int32_t amount, uint32_t from) {
    T t("hero_damage");
    t.value(amount);
    t.value(from);
    return static_cast<int>(7048);
}
void g_hit_send(uint32_t moby, uint32_t kinds, float strength, uint32_t from) {
    T t("hit_send");
    t.value(moby);
    t.value(kinds);
    t.value(strength);
    t.value(from);
}
int g_hit_take(uint32_t moby, uint32_t kinds, rac1_hit* out) {
    T t("hit_take");
    t.value(moby);
    t.value(kinds);
    t.words(out, 10);
    t.fill_struct(out, 10);
    return static_cast<int>(7050);
}
int32_t g_sfx_find(const char* name) {
    T t("sfx_find");
    t.text(name);
    return static_cast<int32_t>(7051);
}
int32_t g_sfx_play(int32_t sound, uint32_t moby, const float pos[3]) {
    T t("sfx_play");
    t.value(sound);
    t.value(moby);
    t.words(pos, 3);
    return static_cast<int32_t>(7052);
}
void g_sfx_stop(int32_t slot) {
    T t("sfx_stop");
    t.value(slot);
}
int g_sfx_active(int32_t slot, int32_t sound) {
    T t("sfx_active");
    t.value(slot);
    t.value(sound);
    return static_cast<int>(7054);
}
int32_t g_trigger_find(const char* name) {
    T t("trigger_find");
    t.text(name);
    return static_cast<int32_t>(7055);
}
int g_trigger_inside(int32_t index) {
    T t("trigger_inside");
    t.value(index);
    return static_cast<int>(7056);
}
uint64_t g_frame_count(void) {
    T t("frame_count");
    return static_cast<uint64_t>(0x123456789abull + 57);
}
uint32_t g_base_spawn(int32_t cls, const float pos[3], float yaw) {
    T t("base_spawn");
    t.value(cls);
    t.words(pos, 3);
    t.value(yaw);
    return static_cast<uint32_t>(7058);
}
uint32_t g_base_moby(uint32_t handle) {
    T t("base_moby");
    t.value(handle);
    return static_cast<uint32_t>(7059);
}
int32_t g_base_free(int32_t cls) {
    T t("base_free");
    t.value(cls);
    return static_cast<int32_t>(7060);
}
int g_vendor_open(void) {
    T t("vendor_open");
    return static_cast<int>(7061);
}
void g_input_hold(int on) {
    T t("input_hold");
    t.value(on);
}
void g_hud_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t abgr, int32_t anchor) {
    T t("hud_rect");
    t.value(x);
    t.value(y);
    t.value(w);
    t.value(h);
    t.value(abgr);
    t.value(anchor);
}
void g_hud_text_ex(int32_t x, int32_t y, uint32_t abgr, float scale, int32_t anchor, const char* text) {
    T t("hud_text_ex");
    t.value(x);
    t.value(y);
    t.value(abgr);
    t.value(scale);
    t.value(anchor);
    t.text(text);
}
int32_t g_hud_text_width(const char* text, float scale) {
    T t("hud_text_width");
    t.text(text);
    t.value(scale);
    return static_cast<int32_t>(7065);
}
int g_base_hunt(uint32_t moby, int on) {
    T t("base_hunt");
    t.value(moby);
    t.value(on);
    return static_cast<int>(7066);
}
int g_light_add(const float pos[3], const float rgb[3], float intensity, float radius) {
    T t("light_add");
    t.words(pos, 3);
    t.words(rgb, 3);
    t.value(intensity);
    t.value(radius);
    return static_cast<int>(7067);
}
int g_base_option(uint32_t handle, int32_t option, int32_t value) {
    T t("base_option");
    t.value(handle);
    t.value(option);
    t.value(value);
    return static_cast<int>(7068);
}
uint32_t g_base_handle(uint32_t moby) {
    T t("base_handle");
    t.value(moby);
    return static_cast<uint32_t>(7069);
}
int32_t g_weapons_owned(int32_t* out, int32_t max) {
    T t("weapons_owned");
    t.fill(out, 1 * static_cast<int>(max));
    t.value(max);
    return static_cast<int32_t>(7070);
}
int g_weapon_equip(int32_t item) {
    T t("weapon_equip");
    t.value(item);
    return static_cast<int>(7071);
}
void g_weapon_allow(const int32_t* items, int32_t n) {
    T t("weapon_allow");
    t.words(items, 1 * static_cast<int>(n));
    t.value(n);
}
int g_ammo_fill(int32_t item) {
    T t("ammo_fill");
    t.value(item);
    return static_cast<int>(7073);
}
int32_t g_import_class(const char* name) {
    T t("import_class");
    t.text(name);
    return static_cast<int32_t>(7074);
}
uint32_t g_import_spawn(int32_t cls, const float pos[3], float yaw) {
    T t("import_spawn");
    t.value(cls);
    t.words(pos, 3);
    t.value(yaw);
    return static_cast<uint32_t>(7075);
}
int32_t g_import_load(const char* name) {
    T t("import_load");
    t.text(name);
    return static_cast<int32_t>(7076);
}
int32_t g_import_release(const char* name) {
    T t("import_release");
    t.text(name);
    return static_cast<int32_t>(7077);
}
int32_t g_rail_find(const char* name) {
    T t("rail_find");
    t.text(name);
    return static_cast<int32_t>(7078);
}
int g_hero_rail(rac1_rail_info* out) {
    T t("hero_rail");
    t.words(out, 11);
    t.fill_struct(out, 11);
    return static_cast<int>(7079);
}
int g_rail_point(int32_t rail, float distance, float out[3], float dir[3]) {
    T t("rail_point");
    t.value(rail);
    t.value(distance);
    t.fill(out, 3);
    t.fill(dir, 3);
    return static_cast<int>(7080);
}
int g_rail_enable(int32_t rail, int on) {
    T t("rail_enable");
    t.value(rail);
    t.value(on);
    return static_cast<int>(7081);
}
int g_hero_rail_attach(int32_t rail, float distance, int32_t direction) {
    T t("hero_rail_attach");
    t.value(rail);
    t.value(distance);
    t.value(direction);
    return static_cast<int>(7082);
}
int g_rail_speed(int32_t rail, float scale) {
    T t("rail_speed");
    t.value(rail);
    t.value(scale);
    return static_cast<int>(7083);
}
int g_item_visit(int32_t item, int on) {
    T t("item_visit");
    t.value(item);
    t.value(on);
    return static_cast<int>(7084);
}
int g_fade(int32_t out_frames, int32_t hold_frames, int32_t in_frames, uint32_t rgb) {
    T t("fade");
    t.value(out_frames);
    t.value(hold_frames);
    t.value(in_frames);
    t.value(rgb);
    return static_cast<int>(7085);
}
int g_camera_set(const rac1_camera* cam) {
    T t("camera_set");
    t.words(cam, 15);
    return static_cast<int>(7086);
}
int g_camera_release(int32_t blend_frames) {
    T t("camera_release");
    t.value(blend_frames);
    return static_cast<int>(7087);
}
int32_t g_hazard_add(const rac1_hazard* h) {
    T t("hazard_add");
    t.words(h, 13);
    return static_cast<int32_t>(7088);
}
int g_hazard_set(int32_t hazard, int on) {
    T t("hazard_set");
    t.value(hazard);
    t.value(on);
    return static_cast<int>(7089);
}
int g_object_follow_path(uint32_t obj, int32_t path, float speed, int32_t mode) {
    T t("object_follow_path");
    t.value(obj);
    t.value(path);
    t.value(speed);
    t.value(mode);
    return static_cast<int>(7090);
}
float g_object_path_at(uint32_t obj) {
    T t("object_path_at");
    t.value(obj);
    return static_cast<float>(91.5f);
}
int g_rail_info(int32_t rail, char* name, int32_t cap, float* length, int32_t* section) {
    T t("rail_info");
    t.value(rail);
    t.fill(name, 1 * static_cast<int>(cap));
    t.value(cap);
    t.fill(length, 1);
    t.fill(section, 1);
    return static_cast<int>(7092);
}
int g_fade_active(void) {
    T t("fade_active");
    return static_cast<int>(7093);
}
int32_t g_path_find(const char* name) {
    T t("path_find");
    t.text(name);
    return static_cast<int32_t>(7094);
}
int32_t g_path_create(const float* xyz, int32_t n) {
    T t("path_create");
    t.words(xyz, 3 * static_cast<int>(n));
    t.value(n);
    return static_cast<int32_t>(7095);
}
int g_object_bind_path(uint32_t moby, const char* slot, int32_t path) {
    T t("object_bind_path");
    t.value(moby);
    t.text(slot);
    t.value(path);
    return static_cast<int>(7096);
}
int g_object_bind(uint32_t moby, const char* slot, uint32_t value) {
    T t("object_bind");
    t.value(moby);
    t.text(slot);
    t.value(value);
    return static_cast<int>(7097);
}
int32_t g_group_create(uint32_t owner, const uint32_t* mobys, int32_t n) {
    T t("group_create");
    t.value(owner);
    t.words(mobys, 1 * static_cast<int>(n));
    t.value(n);
    return static_cast<int32_t>(7098);
}
int32_t g_object_slots(uint32_t moby, char* out, int32_t cap) {
    T t("object_slots");
    t.value(moby);
    t.fill(out, 1 * static_cast<int>(cap));
    t.value(cap);
    return static_cast<int32_t>(7099);
}
int g_session_on(void) {
    T t("session_on");
    return static_cast<int>(7100);
}
int g_checkpoint_set(const char* name) {
    T t("checkpoint_set");
    t.text(name);
    return static_cast<int>(7101);
}
int g_checkpoint_at(const float pos[3], float yaw, const char* name) {
    T t("checkpoint_at");
    t.words(pos, 3);
    t.value(yaw);
    t.text(name);
    return static_cast<int>(7102);
}
int32_t g_checkpoint_get(float pos[3], float* yaw, char* name, int32_t cap) {
    T t("checkpoint_get");
    t.fill(pos, 3);
    t.fill(yaw, 1);
    t.fill(name, 1 * static_cast<int>(cap));
    t.value(cap);
    return static_cast<int32_t>(7103);
}
int32_t g_respawn_policy(int32_t policy) {
    T t("respawn_policy");
    t.value(policy);
    return static_cast<int32_t>(7104);
}
int g_section_load(const char* name) {
    T t("section_load");
    t.text(name);
    return static_cast<int>(7105);
}
int g_section_ready(const char* name) {
    T t("section_ready");
    t.text(name);
    return static_cast<int>(7106);
}
int g_section_enter(const char* name, const char* entry, int32_t fade) {
    T t("section_enter");
    t.text(name);
    t.text(entry);
    t.value(fade);
    return static_cast<int>(7107);
}
int g_section_unload(const char* name) {
    T t("section_unload");
    t.text(name);
    return static_cast<int>(7108);
}
int32_t g_section_current(char* name, int32_t cap) {
    T t("section_current");
    t.fill(name, 1 * static_cast<int>(cap));
    t.value(cap);
    return static_cast<int32_t>(7109);
}
int32_t g_section_policy(const char* name, int32_t policy) {
    T t("section_policy");
    t.text(name);
    t.value(policy);
    return static_cast<int32_t>(7110);
}
int g_hero_build(int32_t level) {
    T t("hero_build");
    t.value(level);
    return static_cast<int>(7111);
}
int32_t g_hero_build_now(void) {
    T t("hero_build_now");
    return static_cast<int32_t>(7112);
}
int g_hero_mode(int32_t mode, uint32_t obj) {
    T t("hero_mode");
    t.value(mode);
    t.value(obj);
    return static_cast<int>(7113);
}
int32_t g_hero_mode_now(void) {
    T t("hero_mode_now");
    return static_cast<int32_t>(7114);
}
int g_boss_set(uint32_t obj) {
    T t("boss_set");
    t.value(obj);
    return static_cast<int>(7115);
}
int32_t g_boss_beaten(const char* name) {
    T t("boss_beaten");
    t.text(name);
    return static_cast<int32_t>(7116);
}
int32_t g_hud_width(void) {
    T t("hud_width");
    return static_cast<int32_t>(7117);
}
int g_game_save(void) {
    T t("game_save");
    return static_cast<int>(7118);
}
int g_game_saving(void) {
    T t("game_saving");
    return static_cast<int>(7119);
}
int32_t g_board_rule(int32_t rule) {
    T t("board_rule");
    t.value(rule);
    return static_cast<int32_t>(7120);
}
void g_board_return(const float pos[3], float yaw) {
    T t("board_return");
    t.words(pos, 3);
    t.value(yaw);
}
void g_board_fall(int32_t set, float z) {
    T t("board_fall");
    t.value(set);
    t.value(z);
}
int32_t g_board_touching(uint32_t* out, int32_t max) {
    T t("board_touching");
    t.fill(out, 1 * static_cast<int>(max));
    t.value(max);
    return static_cast<int32_t>(7123);
}
int g_section_reset(const char* name) {
    T t("section_reset");
    t.text(name);
    return static_cast<int>(7124);
}
int32_t g_hero_energy(int32_t set) {
    T t("hero_energy");
    t.value(set);
    return static_cast<int32_t>(7125);
}
int32_t g_music_track(const char* name, int32_t fade_frames) {
    T t("music_track");
    t.text(name);
    t.value(fade_frames);
    return static_cast<int32_t>(7126);
}
int32_t g_moby_pos(uint32_t moby, float out[3]) {
    T t("moby_pos");
    t.value(moby);
    t.fill(out, 3);
    return static_cast<int32_t>(7128);
}
void g_moby_set_pos(uint32_t moby, const float p[3], uint32_t axes) {
    T t("moby_set_pos");
    t.value(moby);
    t.words(p, 3);
    t.value(axes);
}
float g_moby_yaw(uint32_t moby) {
    T t("moby_yaw");
    t.value(moby);
    return static_cast<float>(130.5f);
}
void g_moby_set_yaw(uint32_t moby, float yaw) {
    T t("moby_set_yaw");
    t.value(moby);
    t.value(yaw);
}
int32_t g_moby_state(uint32_t moby) {
    T t("moby_state");
    t.value(moby);
    return static_cast<int32_t>(7132);
}
void g_moby_set_state(uint32_t moby, int32_t state) {
    T t("moby_set_state");
    t.value(moby);
    t.value(state);
}
uint32_t g_moby_flags(uint32_t moby) {
    T t("moby_flags");
    t.value(moby);
    return static_cast<uint32_t>(7134);
}
uint32_t g_moby_class(uint32_t moby) {
    T t("moby_class");
    t.value(moby);
    return static_cast<uint32_t>(7135);
}
uint32_t g_moby_uid(uint32_t moby) {
    T t("moby_uid");
    t.value(moby);
    return static_cast<uint32_t>(7136);
}
int32_t g_moby_has_pvars(uint32_t moby) {
    T t("moby_has_pvars");
    t.value(moby);
    return static_cast<int32_t>(7137);
}
uint32_t g_moby_pvar(uint32_t moby, uint32_t off) {
    T t("moby_pvar");
    t.value(moby);
    t.value(off);
    return static_cast<uint32_t>(7138);
}
float g_moby_pvarf(uint32_t moby, uint32_t off) {
    T t("moby_pvarf");
    t.value(moby);
    t.value(off);
    return static_cast<float>(139.5f);
}
void g_moby_set_pvar(uint32_t moby, uint32_t off, uint32_t v) {
    T t("moby_set_pvar");
    t.value(moby);
    t.value(off);
    t.value(v);
}
void g_moby_set_pvarf(uint32_t moby, uint32_t off, float v) {
    T t("moby_set_pvarf");
    t.value(moby);
    t.value(off);
    t.value(v);
}
uint32_t g_hero_state(void) {
    T t("hero_state");
    return static_cast<uint32_t>(7142);
}
uint32_t g_hero_item(void) {
    T t("hero_item");
    return static_cast<uint32_t>(7143);
}
void g_hero_set_health(int32_t health) {
    T t("hero_set_health");
    t.value(health);
}
int32_t g_item_owned(int32_t item) {
    T t("item_owned");
    t.value(item);
    return static_cast<int32_t>(7145);
}
void g_item_set_owned(int32_t item, int32_t owned) {
    T t("item_set_owned");
    t.value(item);
    t.value(owned);
}
int32_t g_item_gold(int32_t item) {
    T t("item_gold");
    t.value(item);
    return static_cast<int32_t>(7147);
}
int32_t g_item_text_id(int32_t item, int32_t gold) {
    T t("item_text_id");
    t.value(item);
    t.value(gold);
    return static_cast<int32_t>(7148);
}
int32_t g_game_language(void) {
    T t("game_language");
    return static_cast<int32_t>(7149);
}
int32_t g_text_count(void) {
    T t("text_count");
    return static_cast<int32_t>(7150);
}
int32_t g_text_at(int32_t index, int32_t* id, uint8_t* out, int32_t cap) {
    T t("text_at");
    t.value(index);
    t.fill(id, 1);
    t.fill(out, 1 * static_cast<int>(cap));
    t.value(cap);
    return static_cast<int32_t>(7151);
}
int32_t g_text_find(int32_t id, uint8_t* out, int32_t cap) {
    T t("text_find");
    t.value(id);
    t.fill(out, 1 * static_cast<int>(cap));
    t.value(cap);
    return static_cast<int32_t>(7152);
}
int32_t g_level_current(void) {
    T t("level_current");
    return static_cast<int32_t>(7153);
}
int32_t g_grind_rail_count(void) {
    T t("grind_rail_count");
    return static_cast<int32_t>(7154);
}
int32_t g_grind_rail(int32_t index, float head[4], int32_t* loop, float* pts, int32_t max_pts) {
    T t("grind_rail");
    t.value(index);
    t.fill(head, 4);
    t.fill(loop, 1);
    t.fill(pts, 4 * static_cast<int>(max_pts));
    t.value(max_pts);
    return static_cast<int32_t>(7155);
}
int32_t g_level_path_count(void) {
    T t("level_path_count");
    return static_cast<int32_t>(7156);
}
int32_t g_level_path(int32_t index, float* pts, int32_t max_pts) {
    T t("level_path");
    t.value(index);
    t.fill(pts, 4 * static_cast<int>(max_pts));
    t.value(max_pts);
    return static_cast<int32_t>(7157);
}
void fill_table(rac1_api& t) {
    t.log = g_log;
    t.replaying = g_replaying;
    t.moby_by_uid = g_moby_by_uid;
    t.moby_spawn = g_moby_spawn;
    t.moby_remove = g_moby_remove;
    t.moby_moved = g_moby_moved;
    t.moby_link = g_moby_link;
    t.moby_set_link = g_moby_set_link;
    t.collide_line = g_collide_line;
    t.hero = g_hero;
    t.hero_place = g_hero_place;
    t.bolts = g_bolts;
    t.bolts_add = g_bolts_add;
    t.health = g_health;
    t.sound = g_sound;
    t.music = g_music;
    t.smoke = g_smoke;
    t.hud_text = g_hud_text;
    t.camera_position = g_camera_position;
    t.pad_held = g_pad_held;
    t.pad_pressed = g_pad_pressed;
    t.random = g_random;
    t.class_find = g_class_find;
    t.object_spawn = g_object_spawn;
    t.object_remove = g_object_remove;
    t.object_moby = g_object_moby;
    t.object_of_moby = g_object_of_moby;
    t.object_class = g_object_class;
    t.object_param = g_object_param;
    t.object_named = g_object_named;
    t.object_place = g_object_place;
    t.object_show = g_object_show;
    t.object_solid = g_object_solid;
    t.object_count = g_object_count;
    t.object_at = g_object_at;
    t.collide_ray = g_collide_ray;
    t.objects_near = g_objects_near;
    t.mobys_near = g_mobys_near;
    t.hero_damage = g_hero_damage;
    t.hit_send = g_hit_send;
    t.hit_take = g_hit_take;
    t.sfx_find = g_sfx_find;
    t.sfx_play = g_sfx_play;
    t.sfx_stop = g_sfx_stop;
    t.sfx_active = g_sfx_active;
    t.trigger_find = g_trigger_find;
    t.trigger_inside = g_trigger_inside;
    t.frame_count = g_frame_count;
    t.base_spawn = g_base_spawn;
    t.base_moby = g_base_moby;
    t.base_free = g_base_free;
    t.vendor_open = g_vendor_open;
    t.input_hold = g_input_hold;
    t.hud_rect = g_hud_rect;
    t.hud_text_ex = g_hud_text_ex;
    t.hud_text_width = g_hud_text_width;
    t.base_hunt = g_base_hunt;
    t.light_add = g_light_add;
    t.base_option = g_base_option;
    t.base_handle = g_base_handle;
    t.weapons_owned = g_weapons_owned;
    t.weapon_equip = g_weapon_equip;
    t.weapon_allow = g_weapon_allow;
    t.ammo_fill = g_ammo_fill;
    t.import_class = g_import_class;
    t.import_spawn = g_import_spawn;
    t.import_load = g_import_load;
    t.import_release = g_import_release;
    t.rail_find = g_rail_find;
    t.hero_rail = g_hero_rail;
    t.rail_point = g_rail_point;
    t.rail_enable = g_rail_enable;
    t.hero_rail_attach = g_hero_rail_attach;
    t.rail_speed = g_rail_speed;
    t.item_visit = g_item_visit;
    t.fade = g_fade;
    t.camera_set = g_camera_set;
    t.camera_release = g_camera_release;
    t.hazard_add = g_hazard_add;
    t.hazard_set = g_hazard_set;
    t.object_follow_path = g_object_follow_path;
    t.object_path_at = g_object_path_at;
    t.rail_info = g_rail_info;
    t.fade_active = g_fade_active;
    t.path_find = g_path_find;
    t.path_create = g_path_create;
    t.object_bind_path = g_object_bind_path;
    t.object_bind = g_object_bind;
    t.group_create = g_group_create;
    t.object_slots = g_object_slots;
    t.session_on = g_session_on;
    t.checkpoint_set = g_checkpoint_set;
    t.checkpoint_at = g_checkpoint_at;
    t.checkpoint_get = g_checkpoint_get;
    t.respawn_policy = g_respawn_policy;
    t.section_load = g_section_load;
    t.section_ready = g_section_ready;
    t.section_enter = g_section_enter;
    t.section_unload = g_section_unload;
    t.section_current = g_section_current;
    t.section_policy = g_section_policy;
    t.hero_build = g_hero_build;
    t.hero_build_now = g_hero_build_now;
    t.hero_mode = g_hero_mode;
    t.hero_mode_now = g_hero_mode_now;
    t.boss_set = g_boss_set;
    t.boss_beaten = g_boss_beaten;
    t.hud_width = g_hud_width;
    t.game_save = g_game_save;
    t.game_saving = g_game_saving;
    t.board_rule = g_board_rule;
    t.board_return = g_board_return;
    t.board_fall = g_board_fall;
    t.board_touching = g_board_touching;
    t.section_reset = g_section_reset;
    t.hero_energy = g_hero_energy;
    t.music_track = g_music_track;
    t.moby_pos = g_moby_pos;
    t.moby_set_pos = g_moby_set_pos;
    t.moby_yaw = g_moby_yaw;
    t.moby_set_yaw = g_moby_set_yaw;
    t.moby_state = g_moby_state;
    t.moby_set_state = g_moby_set_state;
    t.moby_flags = g_moby_flags;
    t.moby_class = g_moby_class;
    t.moby_uid = g_moby_uid;
    t.moby_has_pvars = g_moby_has_pvars;
    t.moby_pvar = g_moby_pvar;
    t.moby_pvarf = g_moby_pvarf;
    t.moby_set_pvar = g_moby_set_pvar;
    t.moby_set_pvarf = g_moby_set_pvarf;
    t.hero_state = g_hero_state;
    t.hero_item = g_hero_item;
    t.hero_set_health = g_hero_set_health;
    t.item_owned = g_item_owned;
    t.item_set_owned = g_item_set_owned;
    t.item_gold = g_item_gold;
    t.item_text_id = g_item_text_id;
    t.game_language = g_game_language;
    t.text_count = g_text_count;
    t.text_at = g_text_at;
    t.text_find = g_text_find;
    t.level_current = g_level_current;
    t.grind_rail_count = g_grind_rail_count;
    t.grind_rail = g_grind_rail;
    t.level_path_count = g_level_path_count;
    t.level_path = g_level_path;
}
#endif
#ifdef MOD
static void m_log(int null) {
    (void)null;
    begin("log");
    text("log text 0");
    tell();
    api->log("log text 0");
}
static void m_replaying(int null) {
    (void)null;
    begin("replaying");
    tell();
    const int r = api->replaying();
    if (r != (int)(7008)) wrong("replaying", "its result");
}
static void m_moby_by_uid(int null) {
    (void)null;
    begin("moby_by_uid");
    value((int32_t)100144);
    tell();
    const uint32_t r = api->moby_by_uid((int32_t)100144);
    if (r != (uint32_t)(7009)) wrong("moby_by_uid", "its result");
}
static void m_moby_spawn(int null) {
    (void)null;
    begin("moby_spawn");
    value((int32_t)100160);
    tell();
    const uint32_t r = api->moby_spawn((int32_t)100160);
    if (r != (uint32_t)(7010)) wrong("moby_spawn", "its result");
}
static void m_moby_remove(int null) {
    (void)null;
    begin("moby_remove");
    value((uint32_t)100176);
    tell();
    api->moby_remove((uint32_t)100176);
}
static void m_moby_moved(int null) {
    (void)null;
    begin("moby_moved");
    value((uint32_t)100192);
    tell();
    api->moby_moved((uint32_t)100192);
}
static void m_moby_link(int null) {
    (void)null;
    begin("moby_link");
    value((uint32_t)100208);
    value((uint32_t)100209);
    tell();
    const uint32_t r = api->moby_link((uint32_t)100208, (uint32_t)100209);
    if (r != (uint32_t)(7013)) wrong("moby_link", "its result");
}
static void m_moby_set_link(int null) {
    (void)null;
    begin("moby_set_link");
    value((uint32_t)100224);
    value((uint32_t)100225);
    value((uint32_t)100226);
    tell();
    api->moby_set_link((uint32_t)100224, (uint32_t)100225, (uint32_t)100226);
}
static void m_collide_line(int null) {
    (void)null;
    begin("collide_line");
    static float v0[3]; seed(v0, sizeof v0, 240);
    words(v0, 3, sizeof v0[0]);
    static float v1[3]; seed(v1, sizeof v1, 241);
    words(v1, 3, sizeof v1[0]);
    static float v2[3]; seed(v2, sizeof v2, 242);
    tell();
    const int r = api->collide_line(v0, v1, null ? 0 : v2);
    if (!null) filled("collide_line", v2, 3, sizeof v2[0], 0);
    if (r != (int)(7015)) wrong("collide_line", "its result");
}
static void m_hero(int null) {
    (void)null;
    begin("hero");
    tell();
    const uint32_t r = api->hero();
    if (r != (uint32_t)(7016)) wrong("hero", "its result");
}
static void m_hero_place(int null) {
    (void)null;
    begin("hero_place");
    static float v0[3]; seed(v0, sizeof v0, 272);
    words(v0, 3, sizeof v0[0]);
    valuef(273.25f);
    tell();
    api->hero_place(v0, 273.25f);
}
static void m_bolts(int null) {
    (void)null;
    begin("bolts");
    tell();
    const int32_t r = api->bolts();
    if (r != (int32_t)(7018)) wrong("bolts", "its result");
}
static void m_bolts_add(int null) {
    (void)null;
    begin("bolts_add");
    value((int32_t)100304);
    tell();
    api->bolts_add((int32_t)100304);
}
static void m_health(int null) {
    (void)null;
    begin("health");
    tell();
    const int32_t r = api->health();
    if (r != (int32_t)(7020)) wrong("health", "its result");
}
static void m_sound(int null) {
    (void)null;
    begin("sound");
    value((int32_t)100336);
    value((uint32_t)100337);
    tell();
    const int32_t r = api->sound((int32_t)100336, (uint32_t)100337);
    if (r != (int32_t)(7021)) wrong("sound", "its result");
}
static void m_music(int null) {
    (void)null;
    begin("music");
    value((int32_t)100352);
    tell();
    api->music((int32_t)100352);
}
static void m_smoke(int null) {
    (void)null;
    begin("smoke");
    static float v0[3]; seed(v0, sizeof v0, 368);
    words(v0, 3, sizeof v0[0]);
    static float v1[3]; seed(v1, sizeof v1, 369);
    words(v1, 3, sizeof v1[0]);
    valuef(370.25f);
    tell();
    api->smoke(v0, v1, 370.25f);
}
static void m_hud_text(int null) {
    (void)null;
    begin("hud_text");
    value((int32_t)100384);
    value((int32_t)100385);
    value((uint32_t)100386);
    text("hud_text text 3");
    tell();
    api->hud_text((int32_t)100384, (int32_t)100385, (uint32_t)100386, "hud_text text 3");
}
static void m_camera_position(int null) {
    (void)null;
    begin("camera_position");
    static float v0[3]; seed(v0, sizeof v0, 400);
    tell();
    api->camera_position(v0);
    if (1) filled("camera_position", v0, 3, sizeof v0[0], 0);
}
static void m_pad_held(int null) {
    (void)null;
    begin("pad_held");
    tell();
    const uint32_t r = api->pad_held();
    if (r != (uint32_t)(7026)) wrong("pad_held", "its result");
}
static void m_pad_pressed(int null) {
    (void)null;
    begin("pad_pressed");
    tell();
    const uint32_t r = api->pad_pressed();
    if (r != (uint32_t)(7027)) wrong("pad_pressed", "its result");
}
static void m_random(int null) {
    (void)null;
    begin("random");
    tell();
    const uint32_t r = api->random();
    if (r != (uint32_t)(7028)) wrong("random", "its result");
}
static void m_class_find(int null) {
    (void)null;
    begin("class_find");
    text("class_find text 0");
    tell();
    const int32_t r = api->class_find("class_find text 0");
    if (r != (int32_t)(7031)) wrong("class_find", "its result");
}
static void m_object_spawn(int null) {
    (void)null;
    begin("object_spawn");
    value((int32_t)100512);
    static float v1[3]; seed(v1, sizeof v1, 513);
    words(v1, 3, sizeof v1[0]);
    valuef(514.25f);
    tell();
    const uint32_t r = api->object_spawn((int32_t)100512, v1, 514.25f);
    if (r != (uint32_t)(7032)) wrong("object_spawn", "its result");
}
static void m_object_remove(int null) {
    (void)null;
    begin("object_remove");
    value((uint32_t)100528);
    tell();
    api->object_remove((uint32_t)100528);
}
static void m_object_moby(int null) {
    (void)null;
    begin("object_moby");
    value((uint32_t)100544);
    tell();
    const uint32_t r = api->object_moby((uint32_t)100544);
    if (r != (uint32_t)(7034)) wrong("object_moby", "its result");
}
static void m_object_of_moby(int null) {
    (void)null;
    begin("object_of_moby");
    value((uint32_t)100560);
    tell();
    const uint32_t r = api->object_of_moby((uint32_t)100560);
    if (r != (uint32_t)(7035)) wrong("object_of_moby", "its result");
}
static void m_object_class(int null) {
    (void)null;
    begin("object_class");
    value((uint32_t)100576);
    tell();
    const int32_t r = api->object_class((uint32_t)100576);
    if (r != (int32_t)(7036)) wrong("object_class", "its result");
}
static void m_object_param(int null) {
    (void)null;
    begin("object_param");
    value((uint32_t)100608);
    text("object_param text 1");
    static char v2[5]; seed(v2, sizeof v2, 610);
    value(5);
    tell();
    const int r = api->object_param((uint32_t)100608, "object_param text 1", v2, 5);
    if (1) filled("object_param", v2, 5, sizeof v2[0], 0);
    if (r != (int)(7038)) wrong("object_param", "its result");
}
static void m_object_named(int null) {
    (void)null;
    begin("object_named");
    text("object_named text 0");
    tell();
    const uint32_t r = api->object_named("object_named text 0");
    if (r != (uint32_t)(7039)) wrong("object_named", "its result");
}
static void m_object_place(int null) {
    (void)null;
    begin("object_place");
    value((uint32_t)100640);
    static float v1[3]; seed(v1, sizeof v1, 641);
    words(null ? 0 : v1, 3, sizeof v1[0]);
    static float v2[3]; seed(v2, sizeof v2, 642);
    words(null ? 0 : v2, 3, sizeof v2[0]);
    valuef(643.25f);
    tell();
    api->object_place((uint32_t)100640, null ? 0 : v1, null ? 0 : v2, 643.25f);
}
static void m_object_show(int null) {
    (void)null;
    begin("object_show");
    value((uint32_t)100656);
    value((int)100657);
    tell();
    api->object_show((uint32_t)100656, (int)100657);
}
static void m_object_solid(int null) {
    (void)null;
    begin("object_solid");
    value((uint32_t)100672);
    value((int)100673);
    tell();
    api->object_solid((uint32_t)100672, (int)100673);
}
static void m_object_count(int null) {
    (void)null;
    begin("object_count");
    tell();
    const int32_t r = api->object_count();
    if (r != (int32_t)(7043)) wrong("object_count", "its result");
}
static void m_object_at(int null) {
    (void)null;
    begin("object_at");
    value((int32_t)100704);
    tell();
    const uint32_t r = api->object_at((int32_t)100704);
    if (r != (uint32_t)(7044)) wrong("object_at", "its result");
}
static void m_collide_ray(int null) {
    (void)null;
    begin("collide_ray");
    static float v0[3]; seed(v0, sizeof v0, 720);
    words(v0, 3, sizeof v0[0]);
    static float v1[3]; seed(v1, sizeof v1, 721);
    words(v1, 3, sizeof v1[0]);
    value((uint32_t)100722);
    value((uint32_t)100723);
    static rac1_ray_hit v4[1]; seed(v4, sizeof v4, 724);
    v4->size = sizeof *v4;
    words(null ? 0 : v4, 9, 4);
    tell();
    const int r = api->collide_ray(v0, v1, (uint32_t)100722, (uint32_t)100723, null ? 0 : v4);
    if (!null) filled("collide_ray", v4, 9, sizeof v4[0], 1);
    if (r != (int)(7045)) wrong("collide_ray", "its result");
}
static void m_objects_near(int null) {
    (void)null;
    begin("objects_near");
    static float v0[3]; seed(v0, sizeof v0, 736);
    words(v0, 3, sizeof v0[0]);
    valuef(737.25f);
    static uint32_t v2[5]; seed(v2, sizeof v2, 738);
    value(5);
    tell();
    const int32_t r = api->objects_near(v0, 737.25f, v2, 5);
    if (1) filled("objects_near", v2, 5, sizeof v2[0], 0);
    if (r != (int32_t)(7046)) wrong("objects_near", "its result");
}
static void m_mobys_near(int null) {
    (void)null;
    begin("mobys_near");
    static float v0[3]; seed(v0, sizeof v0, 752);
    words(v0, 3, sizeof v0[0]);
    valuef(753.25f);
    value((int32_t)100754);
    static uint32_t v3[5]; seed(v3, sizeof v3, 755);
    value(5);
    tell();
    const int32_t r = api->mobys_near(v0, 753.25f, (int32_t)100754, v3, 5);
    if (1) filled("mobys_near", v3, 5, sizeof v3[0], 0);
    if (r != (int32_t)(7047)) wrong("mobys_near", "its result");
}
static void m_hero_damage(int null) {
    (void)null;
    begin("hero_damage");
    value((int32_t)100768);
    value((uint32_t)100769);
    tell();
    const int r = api->hero_damage((int32_t)100768, (uint32_t)100769);
    if (r != (int)(7048)) wrong("hero_damage", "its result");
}
static void m_hit_send(int null) {
    (void)null;
    begin("hit_send");
    value((uint32_t)100784);
    value((uint32_t)100785);
    valuef(786.25f);
    value((uint32_t)100787);
    tell();
    api->hit_send((uint32_t)100784, (uint32_t)100785, 786.25f, (uint32_t)100787);
}
static void m_hit_take(int null) {
    (void)null;
    begin("hit_take");
    value((uint32_t)100800);
    value((uint32_t)100801);
    static rac1_hit v2[1]; seed(v2, sizeof v2, 802);
    v2->size = sizeof *v2;
    words(null ? 0 : v2, 10, 4);
    tell();
    const int r = api->hit_take((uint32_t)100800, (uint32_t)100801, null ? 0 : v2);
    if (!null) filled("hit_take", v2, 10, sizeof v2[0], 1);
    if (r != (int)(7050)) wrong("hit_take", "its result");
}
static void m_sfx_find(int null) {
    (void)null;
    begin("sfx_find");
    text("sfx_find text 0");
    tell();
    const int32_t r = api->sfx_find("sfx_find text 0");
    if (r != (int32_t)(7051)) wrong("sfx_find", "its result");
}
static void m_sfx_play(int null) {
    (void)null;
    begin("sfx_play");
    value((int32_t)100832);
    value((uint32_t)100833);
    static float v2[3]; seed(v2, sizeof v2, 834);
    words(null ? 0 : v2, 3, sizeof v2[0]);
    tell();
    const int32_t r = api->sfx_play((int32_t)100832, (uint32_t)100833, null ? 0 : v2);
    if (r != (int32_t)(7052)) wrong("sfx_play", "its result");
}
static void m_sfx_stop(int null) {
    (void)null;
    begin("sfx_stop");
    value((int32_t)100848);
    tell();
    api->sfx_stop((int32_t)100848);
}
static void m_sfx_active(int null) {
    (void)null;
    begin("sfx_active");
    value((int32_t)100864);
    value((int32_t)100865);
    tell();
    const int r = api->sfx_active((int32_t)100864, (int32_t)100865);
    if (r != (int)(7054)) wrong("sfx_active", "its result");
}
static void m_trigger_find(int null) {
    (void)null;
    begin("trigger_find");
    text("trigger_find text 0");
    tell();
    const int32_t r = api->trigger_find("trigger_find text 0");
    if (r != (int32_t)(7055)) wrong("trigger_find", "its result");
}
static void m_trigger_inside(int null) {
    (void)null;
    begin("trigger_inside");
    value((int32_t)100896);
    tell();
    const int r = api->trigger_inside((int32_t)100896);
    if (r != (int)(7056)) wrong("trigger_inside", "its result");
}
static void m_frame_count(int null) {
    (void)null;
    begin("frame_count");
    tell();
    const uint64_t r = api->frame_count();
    if (r != (uint64_t)(0x123456789abull + 57)) wrong("frame_count", "its result");
}
static void m_base_spawn(int null) {
    (void)null;
    begin("base_spawn");
    value((int32_t)100928);
    static float v1[3]; seed(v1, sizeof v1, 929);
    words(v1, 3, sizeof v1[0]);
    valuef(930.25f);
    tell();
    const uint32_t r = api->base_spawn((int32_t)100928, v1, 930.25f);
    if (r != (uint32_t)(7058)) wrong("base_spawn", "its result");
}
static void m_base_moby(int null) {
    (void)null;
    begin("base_moby");
    value((uint32_t)100944);
    tell();
    const uint32_t r = api->base_moby((uint32_t)100944);
    if (r != (uint32_t)(7059)) wrong("base_moby", "its result");
}
static void m_base_free(int null) {
    (void)null;
    begin("base_free");
    value((int32_t)100960);
    tell();
    const int32_t r = api->base_free((int32_t)100960);
    if (r != (int32_t)(7060)) wrong("base_free", "its result");
}
static void m_vendor_open(int null) {
    (void)null;
    begin("vendor_open");
    tell();
    const int r = api->vendor_open();
    if (r != (int)(7061)) wrong("vendor_open", "its result");
}
static void m_input_hold(int null) {
    (void)null;
    begin("input_hold");
    value((int)100992);
    tell();
    api->input_hold((int)100992);
}
static void m_hud_rect(int null) {
    (void)null;
    begin("hud_rect");
    value((int32_t)101008);
    value((int32_t)101009);
    value((int32_t)101010);
    value((int32_t)101011);
    value((uint32_t)101012);
    value((int32_t)101013);
    tell();
    api->hud_rect((int32_t)101008, (int32_t)101009, (int32_t)101010, (int32_t)101011, (uint32_t)101012, (int32_t)101013);
}
static void m_hud_text_ex(int null) {
    (void)null;
    begin("hud_text_ex");
    value((int32_t)101024);
    value((int32_t)101025);
    value((uint32_t)101026);
    valuef(1027.25f);
    value((int32_t)101028);
    text("hud_text_ex text 5");
    tell();
    api->hud_text_ex((int32_t)101024, (int32_t)101025, (uint32_t)101026, 1027.25f, (int32_t)101028, "hud_text_ex text 5");
}
static void m_hud_text_width(int null) {
    (void)null;
    begin("hud_text_width");
    text("hud_text_width text 0");
    valuef(1041.25f);
    tell();
    const int32_t r = api->hud_text_width("hud_text_width text 0", 1041.25f);
    if (r != (int32_t)(7065)) wrong("hud_text_width", "its result");
}
static void m_base_hunt(int null) {
    (void)null;
    begin("base_hunt");
    value((uint32_t)101056);
    value((int)101057);
    tell();
    const int r = api->base_hunt((uint32_t)101056, (int)101057);
    if (r != (int)(7066)) wrong("base_hunt", "its result");
}
static void m_light_add(int null) {
    (void)null;
    begin("light_add");
    static float v0[3]; seed(v0, sizeof v0, 1072);
    words(v0, 3, sizeof v0[0]);
    static float v1[3]; seed(v1, sizeof v1, 1073);
    words(v1, 3, sizeof v1[0]);
    valuef(1074.25f);
    valuef(1075.25f);
    tell();
    const int r = api->light_add(v0, v1, 1074.25f, 1075.25f);
    if (r != (int)(7067)) wrong("light_add", "its result");
}
static void m_base_option(int null) {
    (void)null;
    begin("base_option");
    value((uint32_t)101088);
    value((int32_t)101089);
    value((int32_t)101090);
    tell();
    const int r = api->base_option((uint32_t)101088, (int32_t)101089, (int32_t)101090);
    if (r != (int)(7068)) wrong("base_option", "its result");
}
static void m_base_handle(int null) {
    (void)null;
    begin("base_handle");
    value((uint32_t)101104);
    tell();
    const uint32_t r = api->base_handle((uint32_t)101104);
    if (r != (uint32_t)(7069)) wrong("base_handle", "its result");
}
static void m_weapons_owned(int null) {
    (void)null;
    begin("weapons_owned");
    static int32_t v0[5]; seed(v0, sizeof v0, 1120);
    value(5);
    tell();
    const int32_t r = api->weapons_owned(null ? 0 : v0, 5);
    if (!null) filled("weapons_owned", v0, 5, sizeof v0[0], 0);
    if (r != (int32_t)(7070)) wrong("weapons_owned", "its result");
}
static void m_weapon_equip(int null) {
    (void)null;
    begin("weapon_equip");
    value((int32_t)101136);
    tell();
    const int r = api->weapon_equip((int32_t)101136);
    if (r != (int)(7071)) wrong("weapon_equip", "its result");
}
static void m_weapon_allow(int null) {
    (void)null;
    begin("weapon_allow");
    static int32_t v0[5]; seed(v0, sizeof v0, 1152);
    words(null ? 0 : v0, 5, sizeof v0[0]);
    value(5);
    tell();
    api->weapon_allow(null ? 0 : v0, 5);
}
static void m_ammo_fill(int null) {
    (void)null;
    begin("ammo_fill");
    value((int32_t)101168);
    tell();
    const int r = api->ammo_fill((int32_t)101168);
    if (r != (int)(7073)) wrong("ammo_fill", "its result");
}
static void m_import_class(int null) {
    (void)null;
    begin("import_class");
    text("import_class text 0");
    tell();
    const int32_t r = api->import_class("import_class text 0");
    if (r != (int32_t)(7074)) wrong("import_class", "its result");
}
static void m_import_spawn(int null) {
    (void)null;
    begin("import_spawn");
    value((int32_t)101200);
    static float v1[3]; seed(v1, sizeof v1, 1201);
    words(v1, 3, sizeof v1[0]);
    valuef(1202.25f);
    tell();
    const uint32_t r = api->import_spawn((int32_t)101200, v1, 1202.25f);
    if (r != (uint32_t)(7075)) wrong("import_spawn", "its result");
}
static void m_import_load(int null) {
    (void)null;
    begin("import_load");
    text("import_load text 0");
    tell();
    const int32_t r = api->import_load("import_load text 0");
    if (r != (int32_t)(7076)) wrong("import_load", "its result");
}
static void m_import_release(int null) {
    (void)null;
    begin("import_release");
    text("import_release text 0");
    tell();
    const int32_t r = api->import_release("import_release text 0");
    if (r != (int32_t)(7077)) wrong("import_release", "its result");
}
static void m_rail_find(int null) {
    (void)null;
    begin("rail_find");
    text("rail_find text 0");
    tell();
    const int32_t r = api->rail_find("rail_find text 0");
    if (r != (int32_t)(7078)) wrong("rail_find", "its result");
}
static void m_hero_rail(int null) {
    (void)null;
    begin("hero_rail");
    static rac1_rail_info v0[1]; seed(v0, sizeof v0, 1264);
    v0->size = sizeof *v0;
    words(null ? 0 : v0, 11, 4);
    tell();
    const int r = api->hero_rail(null ? 0 : v0);
    if (!null) filled("hero_rail", v0, 11, sizeof v0[0], 1);
    if (r != (int)(7079)) wrong("hero_rail", "its result");
}
static void m_rail_point(int null) {
    (void)null;
    begin("rail_point");
    value((int32_t)101280);
    valuef(1281.25f);
    static float v2[3]; seed(v2, sizeof v2, 1282);
    static float v3[3]; seed(v3, sizeof v3, 1283);
    tell();
    const int r = api->rail_point((int32_t)101280, 1281.25f, null ? 0 : v2, null ? 0 : v3);
    if (!null) filled("rail_point", v2, 3, sizeof v2[0], 0);
    if (!null) filled("rail_point", v3, 3, sizeof v3[0], 0);
    if (r != (int)(7080)) wrong("rail_point", "its result");
}
static void m_rail_enable(int null) {
    (void)null;
    begin("rail_enable");
    value((int32_t)101296);
    value((int)101297);
    tell();
    const int r = api->rail_enable((int32_t)101296, (int)101297);
    if (r != (int)(7081)) wrong("rail_enable", "its result");
}
static void m_hero_rail_attach(int null) {
    (void)null;
    begin("hero_rail_attach");
    value((int32_t)101312);
    valuef(1313.25f);
    value((int32_t)101314);
    tell();
    const int r = api->hero_rail_attach((int32_t)101312, 1313.25f, (int32_t)101314);
    if (r != (int)(7082)) wrong("hero_rail_attach", "its result");
}
static void m_rail_speed(int null) {
    (void)null;
    begin("rail_speed");
    value((int32_t)101328);
    valuef(1329.25f);
    tell();
    const int r = api->rail_speed((int32_t)101328, 1329.25f);
    if (r != (int)(7083)) wrong("rail_speed", "its result");
}
static void m_item_visit(int null) {
    (void)null;
    begin("item_visit");
    value((int32_t)101344);
    value((int)101345);
    tell();
    const int r = api->item_visit((int32_t)101344, (int)101345);
    if (r != (int)(7084)) wrong("item_visit", "its result");
}
static void m_fade(int null) {
    (void)null;
    begin("fade");
    value((int32_t)101360);
    value((int32_t)101361);
    value((int32_t)101362);
    value((uint32_t)101363);
    tell();
    const int r = api->fade((int32_t)101360, (int32_t)101361, (int32_t)101362, (uint32_t)101363);
    if (r != (int)(7085)) wrong("fade", "its result");
}
static void m_camera_set(int null) {
    (void)null;
    begin("camera_set");
    static rac1_camera v0[1]; seed(v0, sizeof v0, 1376);
    v0->size = sizeof *v0;
    words(v0, 15, 4);
    tell();
    const int r = api->camera_set(v0);
    if (r != (int)(7086)) wrong("camera_set", "its result");
}
static void m_camera_release(int null) {
    (void)null;
    begin("camera_release");
    value((int32_t)101392);
    tell();
    const int r = api->camera_release((int32_t)101392);
    if (r != (int)(7087)) wrong("camera_release", "its result");
}
static void m_hazard_add(int null) {
    (void)null;
    begin("hazard_add");
    static rac1_hazard v0[1]; seed(v0, sizeof v0, 1408);
    v0->size = sizeof *v0;
    words(v0, 13, 4);
    tell();
    const int32_t r = api->hazard_add(v0);
    if (r != (int32_t)(7088)) wrong("hazard_add", "its result");
}
static void m_hazard_set(int null) {
    (void)null;
    begin("hazard_set");
    value((int32_t)101424);
    value((int)101425);
    tell();
    const int r = api->hazard_set((int32_t)101424, (int)101425);
    if (r != (int)(7089)) wrong("hazard_set", "its result");
}
static void m_object_follow_path(int null) {
    (void)null;
    begin("object_follow_path");
    value((uint32_t)101440);
    value((int32_t)101441);
    valuef(1442.25f);
    value((int32_t)101443);
    tell();
    const int r = api->object_follow_path((uint32_t)101440, (int32_t)101441, 1442.25f, (int32_t)101443);
    if (r != (int)(7090)) wrong("object_follow_path", "its result");
}
static void m_object_path_at(int null) {
    (void)null;
    begin("object_path_at");
    value((uint32_t)101456);
    tell();
    const float r = api->object_path_at((uint32_t)101456);
    if (r != (float)(91.5f)) wrong("object_path_at", "its result");
}
static void m_rail_info(int null) {
    (void)null;
    begin("rail_info");
    value((int32_t)101472);
    static char v1[5]; seed(v1, sizeof v1, 1473);
    value(5);
    static float v3[1]; seed(v3, sizeof v3, 1475);
    static int32_t v4[1]; seed(v4, sizeof v4, 1476);
    tell();
    const int r = api->rail_info((int32_t)101472, null ? 0 : v1, 5, null ? 0 : v3, null ? 0 : v4);
    if (!null) filled("rail_info", v1, 5, sizeof v1[0], 0);
    if (!null) filled("rail_info", v3, 1, sizeof v3[0], 0);
    if (!null) filled("rail_info", v4, 1, sizeof v4[0], 0);
    if (r != (int)(7092)) wrong("rail_info", "its result");
}
static void m_fade_active(int null) {
    (void)null;
    begin("fade_active");
    tell();
    const int r = api->fade_active();
    if (r != (int)(7093)) wrong("fade_active", "its result");
}
static void m_path_find(int null) {
    (void)null;
    begin("path_find");
    text("path_find text 0");
    tell();
    const int32_t r = api->path_find("path_find text 0");
    if (r != (int32_t)(7094)) wrong("path_find", "its result");
}
static void m_path_create(int null) {
    (void)null;
    begin("path_create");
    static float v0[15]; seed(v0, sizeof v0, 1520);
    words(v0, 15, sizeof v0[0]);
    value(5);
    tell();
    const int32_t r = api->path_create(v0, 5);
    if (r != (int32_t)(7095)) wrong("path_create", "its result");
}
static void m_object_bind_path(int null) {
    (void)null;
    begin("object_bind_path");
    value((uint32_t)101536);
    text("object_bind_path text 1");
    value((int32_t)101538);
    tell();
    const int r = api->object_bind_path((uint32_t)101536, "object_bind_path text 1", (int32_t)101538);
    if (r != (int)(7096)) wrong("object_bind_path", "its result");
}
static void m_object_bind(int null) {
    (void)null;
    begin("object_bind");
    value((uint32_t)101552);
    text("object_bind text 1");
    value((uint32_t)101554);
    tell();
    const int r = api->object_bind((uint32_t)101552, "object_bind text 1", (uint32_t)101554);
    if (r != (int)(7097)) wrong("object_bind", "its result");
}
static void m_group_create(int null) {
    (void)null;
    begin("group_create");
    value((uint32_t)101568);
    static uint32_t v1[5]; seed(v1, sizeof v1, 1569);
    words(v1, 5, sizeof v1[0]);
    value(5);
    tell();
    const int32_t r = api->group_create((uint32_t)101568, v1, 5);
    if (r != (int32_t)(7098)) wrong("group_create", "its result");
}
static void m_object_slots(int null) {
    (void)null;
    begin("object_slots");
    value((uint32_t)101584);
    static char v1[5]; seed(v1, sizeof v1, 1585);
    value(5);
    tell();
    const int32_t r = api->object_slots((uint32_t)101584, v1, 5);
    if (1) filled("object_slots", v1, 5, sizeof v1[0], 0);
    if (r != (int32_t)(7099)) wrong("object_slots", "its result");
}
static void m_session_on(int null) {
    (void)null;
    begin("session_on");
    tell();
    const int r = api->session_on();
    if (r != (int)(7100)) wrong("session_on", "its result");
}
static void m_checkpoint_set(int null) {
    (void)null;
    begin("checkpoint_set");
    text("checkpoint_set text 0");
    tell();
    const int r = api->checkpoint_set("checkpoint_set text 0");
    if (r != (int)(7101)) wrong("checkpoint_set", "its result");
}
static void m_checkpoint_at(int null) {
    (void)null;
    begin("checkpoint_at");
    static float v0[3]; seed(v0, sizeof v0, 1632);
    words(v0, 3, sizeof v0[0]);
    valuef(1633.25f);
    text(null ? 0 : "checkpoint_at text 2");
    tell();
    const int r = api->checkpoint_at(v0, 1633.25f, null ? 0 : "checkpoint_at text 2");
    if (r != (int)(7102)) wrong("checkpoint_at", "its result");
}
static void m_checkpoint_get(int null) {
    (void)null;
    begin("checkpoint_get");
    static float v0[3]; seed(v0, sizeof v0, 1648);
    static float v1[1]; seed(v1, sizeof v1, 1649);
    static char v2[5]; seed(v2, sizeof v2, 1650);
    value(5);
    tell();
    const int32_t r = api->checkpoint_get(null ? 0 : v0, null ? 0 : v1, null ? 0 : v2, 5);
    if (!null) filled("checkpoint_get", v0, 3, sizeof v0[0], 0);
    if (!null) filled("checkpoint_get", v1, 1, sizeof v1[0], 0);
    if (!null) filled("checkpoint_get", v2, 5, sizeof v2[0], 0);
    if (r != (int32_t)(7103)) wrong("checkpoint_get", "its result");
}
static void m_respawn_policy(int null) {
    (void)null;
    begin("respawn_policy");
    value((int32_t)101664);
    tell();
    const int32_t r = api->respawn_policy((int32_t)101664);
    if (r != (int32_t)(7104)) wrong("respawn_policy", "its result");
}
static void m_section_load(int null) {
    (void)null;
    begin("section_load");
    text("section_load text 0");
    tell();
    const int r = api->section_load("section_load text 0");
    if (r != (int)(7105)) wrong("section_load", "its result");
}
static void m_section_ready(int null) {
    (void)null;
    begin("section_ready");
    text("section_ready text 0");
    tell();
    const int r = api->section_ready("section_ready text 0");
    if (r != (int)(7106)) wrong("section_ready", "its result");
}
static void m_section_enter(int null) {
    (void)null;
    begin("section_enter");
    text("section_enter text 0");
    text(null ? 0 : "section_enter text 1");
    value((int32_t)101714);
    tell();
    const int r = api->section_enter("section_enter text 0", null ? 0 : "section_enter text 1", (int32_t)101714);
    if (r != (int)(7107)) wrong("section_enter", "its result");
}
static void m_section_unload(int null) {
    (void)null;
    begin("section_unload");
    text("section_unload text 0");
    tell();
    const int r = api->section_unload("section_unload text 0");
    if (r != (int)(7108)) wrong("section_unload", "its result");
}
static void m_section_current(int null) {
    (void)null;
    begin("section_current");
    static char v0[5]; seed(v0, sizeof v0, 1744);
    value(5);
    tell();
    const int32_t r = api->section_current(null ? 0 : v0, 5);
    if (!null) filled("section_current", v0, 5, sizeof v0[0], 0);
    if (r != (int32_t)(7109)) wrong("section_current", "its result");
}
static void m_section_policy(int null) {
    (void)null;
    begin("section_policy");
    text("section_policy text 0");
    value((int32_t)101761);
    tell();
    const int32_t r = api->section_policy("section_policy text 0", (int32_t)101761);
    if (r != (int32_t)(7110)) wrong("section_policy", "its result");
}
static void m_hero_build(int null) {
    (void)null;
    begin("hero_build");
    value((int32_t)101776);
    tell();
    const int r = api->hero_build((int32_t)101776);
    if (r != (int)(7111)) wrong("hero_build", "its result");
}
static void m_hero_build_now(int null) {
    (void)null;
    begin("hero_build_now");
    tell();
    const int32_t r = api->hero_build_now();
    if (r != (int32_t)(7112)) wrong("hero_build_now", "its result");
}
static void m_hero_mode(int null) {
    (void)null;
    begin("hero_mode");
    value((int32_t)101808);
    value((uint32_t)101809);
    tell();
    const int r = api->hero_mode((int32_t)101808, (uint32_t)101809);
    if (r != (int)(7113)) wrong("hero_mode", "its result");
}
static void m_hero_mode_now(int null) {
    (void)null;
    begin("hero_mode_now");
    tell();
    const int32_t r = api->hero_mode_now();
    if (r != (int32_t)(7114)) wrong("hero_mode_now", "its result");
}
static void m_boss_set(int null) {
    (void)null;
    begin("boss_set");
    value((uint32_t)101840);
    tell();
    const int r = api->boss_set((uint32_t)101840);
    if (r != (int)(7115)) wrong("boss_set", "its result");
}
static void m_boss_beaten(int null) {
    (void)null;
    begin("boss_beaten");
    text(null ? 0 : "boss_beaten text 0");
    tell();
    const int32_t r = api->boss_beaten(null ? 0 : "boss_beaten text 0");
    if (r != (int32_t)(7116)) wrong("boss_beaten", "its result");
}
static void m_hud_width(int null) {
    (void)null;
    begin("hud_width");
    tell();
    const int32_t r = api->hud_width();
    if (r != (int32_t)(7117)) wrong("hud_width", "its result");
}
static void m_game_save(int null) {
    (void)null;
    begin("game_save");
    tell();
    const int r = api->game_save();
    if (r != (int)(7118)) wrong("game_save", "its result");
}
static void m_game_saving(int null) {
    (void)null;
    begin("game_saving");
    tell();
    const int r = api->game_saving();
    if (r != (int)(7119)) wrong("game_saving", "its result");
}
static void m_board_rule(int null) {
    (void)null;
    begin("board_rule");
    value((int32_t)101920);
    tell();
    const int32_t r = api->board_rule((int32_t)101920);
    if (r != (int32_t)(7120)) wrong("board_rule", "its result");
}
static void m_board_return(int null) {
    (void)null;
    begin("board_return");
    static float v0[3]; seed(v0, sizeof v0, 1936);
    words(null ? 0 : v0, 3, sizeof v0[0]);
    valuef(1937.25f);
    tell();
    api->board_return(null ? 0 : v0, 1937.25f);
}
static void m_board_fall(int null) {
    (void)null;
    begin("board_fall");
    value((int32_t)101952);
    valuef(1953.25f);
    tell();
    api->board_fall((int32_t)101952, 1953.25f);
}
static void m_board_touching(int null) {
    (void)null;
    begin("board_touching");
    static uint32_t v0[5]; seed(v0, sizeof v0, 1968);
    value(5);
    tell();
    const int32_t r = api->board_touching(v0, 5);
    if (1) filled("board_touching", v0, 5, sizeof v0[0], 0);
    if (r != (int32_t)(7123)) wrong("board_touching", "its result");
}
static void m_section_reset(int null) {
    (void)null;
    begin("section_reset");
    text("section_reset text 0");
    tell();
    const int r = api->section_reset("section_reset text 0");
    if (r != (int)(7124)) wrong("section_reset", "its result");
}
static void m_hero_energy(int null) {
    (void)null;
    begin("hero_energy");
    value((int32_t)102000);
    tell();
    const int32_t r = api->hero_energy((int32_t)102000);
    if (r != (int32_t)(7125)) wrong("hero_energy", "its result");
}
static void m_music_track(int null) {
    (void)null;
    begin("music_track");
    text(null ? 0 : "music_track text 0");
    value((int32_t)102017);
    tell();
    const int32_t r = api->music_track(null ? 0 : "music_track text 0", (int32_t)102017);
    if (r != (int32_t)(7126)) wrong("music_track", "its result");
}
static void m_moby_pos(int null) {
    (void)null;
    begin("moby_pos");
    value((uint32_t)102048);
    static float v1[3]; seed(v1, sizeof v1, 2049);
    tell();
    const int32_t r = api->moby_pos((uint32_t)102048, v1);
    if (1) filled("moby_pos", v1, 3, sizeof v1[0], 0);
    if (r != (int32_t)(7128)) wrong("moby_pos", "its result");
}
static void m_moby_set_pos(int null) {
    (void)null;
    begin("moby_set_pos");
    value((uint32_t)102064);
    static float v1[3]; seed(v1, sizeof v1, 2065);
    words(v1, 3, sizeof v1[0]);
    value((uint32_t)102066);
    tell();
    api->moby_set_pos((uint32_t)102064, v1, (uint32_t)102066);
}
static void m_moby_yaw(int null) {
    (void)null;
    begin("moby_yaw");
    value((uint32_t)102080);
    tell();
    const float r = api->moby_yaw((uint32_t)102080);
    if (r != (float)(130.5f)) wrong("moby_yaw", "its result");
}
static void m_moby_set_yaw(int null) {
    (void)null;
    begin("moby_set_yaw");
    value((uint32_t)102096);
    valuef(2097.25f);
    tell();
    api->moby_set_yaw((uint32_t)102096, 2097.25f);
}
static void m_moby_state(int null) {
    (void)null;
    begin("moby_state");
    value((uint32_t)102112);
    tell();
    const int32_t r = api->moby_state((uint32_t)102112);
    if (r != (int32_t)(7132)) wrong("moby_state", "its result");
}
static void m_moby_set_state(int null) {
    (void)null;
    begin("moby_set_state");
    value((uint32_t)102128);
    value((int32_t)102129);
    tell();
    api->moby_set_state((uint32_t)102128, (int32_t)102129);
}
static void m_moby_flags(int null) {
    (void)null;
    begin("moby_flags");
    value((uint32_t)102144);
    tell();
    const uint32_t r = api->moby_flags((uint32_t)102144);
    if (r != (uint32_t)(7134)) wrong("moby_flags", "its result");
}
static void m_moby_class(int null) {
    (void)null;
    begin("moby_class");
    value((uint32_t)102160);
    tell();
    const uint32_t r = api->moby_class((uint32_t)102160);
    if (r != (uint32_t)(7135)) wrong("moby_class", "its result");
}
static void m_moby_uid(int null) {
    (void)null;
    begin("moby_uid");
    value((uint32_t)102176);
    tell();
    const uint32_t r = api->moby_uid((uint32_t)102176);
    if (r != (uint32_t)(7136)) wrong("moby_uid", "its result");
}
static void m_moby_has_pvars(int null) {
    (void)null;
    begin("moby_has_pvars");
    value((uint32_t)102192);
    tell();
    const int32_t r = api->moby_has_pvars((uint32_t)102192);
    if (r != (int32_t)(7137)) wrong("moby_has_pvars", "its result");
}
static void m_moby_pvar(int null) {
    (void)null;
    begin("moby_pvar");
    value((uint32_t)102208);
    value((uint32_t)102209);
    tell();
    const uint32_t r = api->moby_pvar((uint32_t)102208, (uint32_t)102209);
    if (r != (uint32_t)(7138)) wrong("moby_pvar", "its result");
}
static void m_moby_pvarf(int null) {
    (void)null;
    begin("moby_pvarf");
    value((uint32_t)102224);
    value((uint32_t)102225);
    tell();
    const float r = api->moby_pvarf((uint32_t)102224, (uint32_t)102225);
    if (r != (float)(139.5f)) wrong("moby_pvarf", "its result");
}
static void m_moby_set_pvar(int null) {
    (void)null;
    begin("moby_set_pvar");
    value((uint32_t)102240);
    value((uint32_t)102241);
    value((uint32_t)102242);
    tell();
    api->moby_set_pvar((uint32_t)102240, (uint32_t)102241, (uint32_t)102242);
}
static void m_moby_set_pvarf(int null) {
    (void)null;
    begin("moby_set_pvarf");
    value((uint32_t)102256);
    value((uint32_t)102257);
    valuef(2258.25f);
    tell();
    api->moby_set_pvarf((uint32_t)102256, (uint32_t)102257, 2258.25f);
}
static void m_hero_state(int null) {
    (void)null;
    begin("hero_state");
    tell();
    const uint32_t r = api->hero_state();
    if (r != (uint32_t)(7142)) wrong("hero_state", "its result");
}
static void m_hero_item(int null) {
    (void)null;
    begin("hero_item");
    tell();
    const uint32_t r = api->hero_item();
    if (r != (uint32_t)(7143)) wrong("hero_item", "its result");
}
static void m_hero_set_health(int null) {
    (void)null;
    begin("hero_set_health");
    value((int32_t)102304);
    tell();
    api->hero_set_health((int32_t)102304);
}
static void m_item_owned(int null) {
    (void)null;
    begin("item_owned");
    value((int32_t)102320);
    tell();
    const int32_t r = api->item_owned((int32_t)102320);
    if (r != (int32_t)(7145)) wrong("item_owned", "its result");
}
static void m_item_set_owned(int null) {
    (void)null;
    begin("item_set_owned");
    value((int32_t)102336);
    value((int32_t)102337);
    tell();
    api->item_set_owned((int32_t)102336, (int32_t)102337);
}
static void m_item_gold(int null) {
    (void)null;
    begin("item_gold");
    value((int32_t)102352);
    tell();
    const int32_t r = api->item_gold((int32_t)102352);
    if (r != (int32_t)(7147)) wrong("item_gold", "its result");
}
static void m_item_text_id(int null) {
    (void)null;
    begin("item_text_id");
    value((int32_t)102368);
    value((int32_t)102369);
    tell();
    const int32_t r = api->item_text_id((int32_t)102368, (int32_t)102369);
    if (r != (int32_t)(7148)) wrong("item_text_id", "its result");
}
static void m_game_language(int null) {
    (void)null;
    begin("game_language");
    tell();
    const int32_t r = api->game_language();
    if (r != (int32_t)(7149)) wrong("game_language", "its result");
}
static void m_text_count(int null) {
    (void)null;
    begin("text_count");
    tell();
    const int32_t r = api->text_count();
    if (r != (int32_t)(7150)) wrong("text_count", "its result");
}
static void m_text_at(int null) {
    (void)null;
    begin("text_at");
    value((int32_t)102416);
    static int32_t v1[1]; seed(v1, sizeof v1, 2417);
    static uint8_t v2[5]; seed(v2, sizeof v2, 2418);
    value(5);
    tell();
    const int32_t r = api->text_at((int32_t)102416, null ? 0 : v1, v2, 5);
    if (!null) filled("text_at", v1, 1, sizeof v1[0], 0);
    if (1) filled("text_at", v2, 5, sizeof v2[0], 0);
    if (r != (int32_t)(7151)) wrong("text_at", "its result");
}
static void m_text_find(int null) {
    (void)null;
    begin("text_find");
    value((int32_t)102432);
    static uint8_t v1[5]; seed(v1, sizeof v1, 2433);
    value(5);
    tell();
    const int32_t r = api->text_find((int32_t)102432, v1, 5);
    if (1) filled("text_find", v1, 5, sizeof v1[0], 0);
    if (r != (int32_t)(7152)) wrong("text_find", "its result");
}
static void m_level_current(int null) {
    (void)null;
    begin("level_current");
    tell();
    const int32_t r = api->level_current();
    if (r != (int32_t)(7153)) wrong("level_current", "its result");
}
static void m_grind_rail_count(int null) {
    (void)null;
    begin("grind_rail_count");
    tell();
    const int32_t r = api->grind_rail_count();
    if (r != (int32_t)(7154)) wrong("grind_rail_count", "its result");
}
static void m_grind_rail(int null) {
    (void)null;
    begin("grind_rail");
    value((int32_t)102480);
    static float v1[4]; seed(v1, sizeof v1, 2481);
    static int32_t v2[1]; seed(v2, sizeof v2, 2482);
    static float v3[20]; seed(v3, sizeof v3, 2483);
    value(5);
    tell();
    const int32_t r = api->grind_rail((int32_t)102480, null ? 0 : v1, null ? 0 : v2, v3, 5);
    if (!null) filled("grind_rail", v1, 4, sizeof v1[0], 0);
    if (!null) filled("grind_rail", v2, 1, sizeof v2[0], 0);
    if (1) filled("grind_rail", v3, 20, sizeof v3[0], 0);
    if (r != (int32_t)(7155)) wrong("grind_rail", "its result");
}
static void m_level_path_count(int null) {
    (void)null;
    begin("level_path_count");
    tell();
    const int32_t r = api->level_path_count();
    if (r != (int32_t)(7156)) wrong("level_path_count", "its result");
}
static void m_level_path(int null) {
    (void)null;
    begin("level_path");
    value((int32_t)102512);
    static float v1[20]; seed(v1, sizeof v1, 2513);
    value(5);
    tell();
    const int32_t r = api->level_path((int32_t)102512, v1, 5);
    if (1) filled("level_path", v1, 20, sizeof v1[0], 0);
    if (r != (int32_t)(7157)) wrong("level_path", "its result");
}
static void (*const kCalls[])(int) = {
    m_log,
    m_replaying,
    m_moby_by_uid,
    m_moby_spawn,
    m_moby_remove,
    m_moby_moved,
    m_moby_link,
    m_moby_set_link,
    m_collide_line,
    m_hero,
    m_hero_place,
    m_bolts,
    m_bolts_add,
    m_health,
    m_sound,
    m_music,
    m_smoke,
    m_hud_text,
    m_camera_position,
    m_pad_held,
    m_pad_pressed,
    m_random,
    m_class_find,
    m_object_spawn,
    m_object_remove,
    m_object_moby,
    m_object_of_moby,
    m_object_class,
    m_object_param,
    m_object_named,
    m_object_place,
    m_object_show,
    m_object_solid,
    m_object_count,
    m_object_at,
    m_collide_ray,
    m_objects_near,
    m_mobys_near,
    m_hero_damage,
    m_hit_send,
    m_hit_take,
    m_sfx_find,
    m_sfx_play,
    m_sfx_stop,
    m_sfx_active,
    m_trigger_find,
    m_trigger_inside,
    m_frame_count,
    m_base_spawn,
    m_base_moby,
    m_base_free,
    m_vendor_open,
    m_input_hold,
    m_hud_rect,
    m_hud_text_ex,
    m_hud_text_width,
    m_base_hunt,
    m_light_add,
    m_base_option,
    m_base_handle,
    m_weapons_owned,
    m_weapon_equip,
    m_weapon_allow,
    m_ammo_fill,
    m_import_class,
    m_import_spawn,
    m_import_load,
    m_import_release,
    m_rail_find,
    m_hero_rail,
    m_rail_point,
    m_rail_enable,
    m_hero_rail_attach,
    m_rail_speed,
    m_item_visit,
    m_fade,
    m_camera_set,
    m_camera_release,
    m_hazard_add,
    m_hazard_set,
    m_object_follow_path,
    m_object_path_at,
    m_rail_info,
    m_fade_active,
    m_path_find,
    m_path_create,
    m_object_bind_path,
    m_object_bind,
    m_group_create,
    m_object_slots,
    m_session_on,
    m_checkpoint_set,
    m_checkpoint_at,
    m_checkpoint_get,
    m_respawn_policy,
    m_section_load,
    m_section_ready,
    m_section_enter,
    m_section_unload,
    m_section_current,
    m_section_policy,
    m_hero_build,
    m_hero_build_now,
    m_hero_mode,
    m_hero_mode_now,
    m_boss_set,
    m_boss_beaten,
    m_hud_width,
    m_game_save,
    m_game_saving,
    m_board_rule,
    m_board_return,
    m_board_fall,
    m_board_touching,
    m_section_reset,
    m_hero_energy,
    m_music_track,
    m_moby_pos,
    m_moby_set_pos,
    m_moby_yaw,
    m_moby_set_yaw,
    m_moby_state,
    m_moby_set_state,
    m_moby_flags,
    m_moby_class,
    m_moby_uid,
    m_moby_has_pvars,
    m_moby_pvar,
    m_moby_pvarf,
    m_moby_set_pvar,
    m_moby_set_pvarf,
    m_hero_state,
    m_hero_item,
    m_hero_set_health,
    m_item_owned,
    m_item_set_owned,
    m_item_gold,
    m_item_text_id,
    m_game_language,
    m_text_count,
    m_text_at,
    m_text_find,
    m_level_current,
    m_grind_rail_count,
    m_grind_rail,
    m_level_path_count,
    m_level_path,
};
#endif

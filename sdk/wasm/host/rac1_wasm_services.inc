/* Written by tools/sdk/wasm_bindings.py from sdk/profiles/rac1_mod.h: do not edit. The game's side: each import checked, copied, given to the game's table. */

static_assert(sizeof(rac1_camera) == 60, "the same layout as the mod's");
static_assert(sizeof(rac1_hazard) == 52, "the same layout as the mod's");
static_assert(sizeof(rac1_hit) == 40, "the same layout as the mod's");
static_assert(sizeof(rac1_rail_info) == 44, "the same layout as the mod's");
static_assert(sizeof(rac1_ray_hit) == 36, "the same layout as the mod's");

void s_log(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "log", b.api->log != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    b.api->log(a0.get());
    if (!b.end(c)) return;
}

void s_replaying(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "replaying", b.api->replaying != nullptr)) return;
    const int r = b.api->replaying();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_by_uid(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_by_uid", b.api->moby_by_uid != nullptr)) return;
    const uint32_t r = b.api->moby_by_uid(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_spawn(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_spawn", b.api->moby_spawn != nullptr)) return;
    const uint32_t r = b.api->moby_spawn(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_remove(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_remove", b.api->moby_remove != nullptr)) return;
    b.api->moby_remove(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_moby_moved(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_moved", b.api->moby_moved != nullptr)) return;
    b.api->moby_moved(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_moby_link(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_link", b.api->moby_link != nullptr)) return;
    const uint32_t r = b.api->moby_link(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_set_link(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_set_link", b.api->moby_set_link != nullptr)) return;
    b.api->moby_set_link(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)), static_cast<uint32_t>(c.u32(2)));
    if (!b.end(c)) return;
}

void s_collide_line(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "collide_line", b.api->collide_line != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    InArray<float> a1(b, c, 1, 3, false);
    OutArray<float> a2(b, c, 2, 3, true);
    if (c.trapped()) return;
    const int r = b.api->collide_line(a0.get(), a1.get(), a2.get());
    if (!b.end(c)) return;
    a2.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero", b.api->hero != nullptr)) return;
    const uint32_t r = b.api->hero();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_place(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_place", b.api->hero_place != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    if (c.trapped()) return;
    b.api->hero_place(a0.get(), c.f32(1));
    if (!b.end(c)) return;
}

void s_bolts(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "bolts", b.api->bolts != nullptr)) return;
    const int32_t r = b.api->bolts();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_bolts_add(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "bolts_add", b.api->bolts_add != nullptr)) return;
    b.api->bolts_add(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_health(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "health", b.api->health != nullptr)) return;
    const int32_t r = b.api->health();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_sound(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "sound", b.api->sound != nullptr)) return;
    const int32_t r = b.api->sound(static_cast<int32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_music(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "music", b.api->music != nullptr)) return;
    b.api->music(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_smoke(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "smoke", b.api->smoke != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    InArray<float> a1(b, c, 1, 3, false);
    if (c.trapped()) return;
    b.api->smoke(a0.get(), a1.get(), c.f32(2));
    if (!b.end(c)) return;
}

void s_hud_text(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hud_text", b.api->hud_text != nullptr)) return;
    InString a3(b, c, 3, false);
    if (c.trapped()) return;
    b.api->hud_text(static_cast<int32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)), static_cast<uint32_t>(c.u32(2)), a3.get());
    if (!b.end(c)) return;
}

void s_camera_position(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "camera_position", b.api->camera_position != nullptr)) return;
    OutArray<float> a0(b, c, 0, 3, false);
    if (c.trapped()) return;
    b.api->camera_position(a0.get());
    if (!b.end(c)) return;
    a0.give(b, c);
}

void s_pad_held(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "pad_held", b.api->pad_held != nullptr)) return;
    const uint32_t r = b.api->pad_held();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_pad_pressed(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "pad_pressed", b.api->pad_pressed != nullptr)) return;
    const uint32_t r = b.api->pad_pressed();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_random(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "random", b.api->random != nullptr)) return;
    const uint32_t r = b.api->random();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_class_find(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "class_find", b.api->class_find != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->class_find(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_spawn(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_spawn", b.api->object_spawn != nullptr)) return;
    InArray<float> a1(b, c, 1, 3, false);
    if (c.trapped()) return;
    const uint32_t r = b.api->object_spawn(static_cast<int32_t>(c.u32(0)), a1.get(), c.f32(2));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_remove(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_remove", b.api->object_remove != nullptr)) return;
    b.api->object_remove(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_object_moby(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_moby", b.api->object_moby != nullptr)) return;
    const uint32_t r = b.api->object_moby(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_of_moby(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_of_moby", b.api->object_of_moby != nullptr)) return;
    const uint32_t r = b.api->object_of_moby(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_class(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_class", b.api->object_class != nullptr)) return;
    const int32_t r = b.api->object_class(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_param(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_param", b.api->object_param != nullptr)) return;
    InString a1(b, c, 1, false);
    OutArray<char> a2(b, c, 2, count(c.i32(3), 1), false);
    if (c.trapped()) return;
    const int r = b.api->object_param(static_cast<uint32_t>(c.u32(0)), a1.get(), a2.get(), static_cast<size_t>(c.u32(3)));
    if (!b.end(c)) return;
    a2.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_named(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_named", b.api->object_named != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const uint32_t r = b.api->object_named(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_place(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_place", b.api->object_place != nullptr)) return;
    InArray<float> a1(b, c, 1, 3, true);
    InArray<float> a2(b, c, 2, 3, true);
    if (c.trapped()) return;
    b.api->object_place(static_cast<uint32_t>(c.u32(0)), a1.get(), a2.get(), c.f32(3));
    if (!b.end(c)) return;
}

void s_object_show(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_show", b.api->object_show != nullptr)) return;
    b.api->object_show(static_cast<uint32_t>(c.u32(0)), static_cast<int>(c.u32(1)));
    if (!b.end(c)) return;
}

void s_object_solid(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_solid", b.api->object_solid != nullptr)) return;
    b.api->object_solid(static_cast<uint32_t>(c.u32(0)), static_cast<int>(c.u32(1)));
    if (!b.end(c)) return;
}

void s_object_count(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_count", b.api->object_count != nullptr)) return;
    const int32_t r = b.api->object_count();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_at(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_at", b.api->object_at != nullptr)) return;
    const uint32_t r = b.api->object_at(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_collide_ray(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "collide_ray", b.api->collide_ray != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    InArray<float> a1(b, c, 1, 3, false);
    OutStruct<rac1_ray_hit> a4(b, c, 4, true);
    if (c.trapped()) return;
    const int r = b.api->collide_ray(a0.get(), a1.get(), static_cast<uint32_t>(c.u32(2)), static_cast<uint32_t>(c.u32(3)), a4.get());
    if (!b.end(c)) return;
    a4.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_objects_near(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "objects_near", b.api->objects_near != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    OutArray<uint32_t> a2(b, c, 2, count(c.i32(3), 1), false);
    if (c.trapped()) return;
    const int32_t r = b.api->objects_near(a0.get(), c.f32(1), a2.get(), static_cast<int32_t>(c.u32(3)));
    if (!b.end(c)) return;
    a2.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_mobys_near(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "mobys_near", b.api->mobys_near != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    OutArray<uint32_t> a3(b, c, 3, count(c.i32(4), 1), false);
    if (c.trapped()) return;
    const int32_t r = b.api->mobys_near(a0.get(), c.f32(1), static_cast<int32_t>(c.u32(2)), a3.get(), static_cast<int32_t>(c.u32(4)));
    if (!b.end(c)) return;
    a3.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_damage(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_damage", b.api->hero_damage != nullptr)) return;
    const int r = b.api->hero_damage(static_cast<int32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hit_send(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hit_send", b.api->hit_send != nullptr)) return;
    b.api->hit_send(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)), c.f32(2), static_cast<uint32_t>(c.u32(3)));
    if (!b.end(c)) return;
}

void s_hit_take(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hit_take", b.api->hit_take != nullptr)) return;
    OutStruct<rac1_hit> a2(b, c, 2, true);
    if (c.trapped()) return;
    const int r = b.api->hit_take(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)), a2.get());
    if (!b.end(c)) return;
    a2.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_sfx_find(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "sfx_find", b.api->sfx_find != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->sfx_find(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_sfx_play(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "sfx_play", b.api->sfx_play != nullptr)) return;
    InArray<float> a2(b, c, 2, 3, true);
    if (c.trapped()) return;
    const int32_t r = b.api->sfx_play(static_cast<int32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)), a2.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_sfx_stop(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "sfx_stop", b.api->sfx_stop != nullptr)) return;
    b.api->sfx_stop(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_sfx_active(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "sfx_active", b.api->sfx_active != nullptr)) return;
    const int r = b.api->sfx_active(static_cast<int32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_trigger_find(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "trigger_find", b.api->trigger_find != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->trigger_find(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_trigger_inside(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "trigger_inside", b.api->trigger_inside != nullptr)) return;
    const int r = b.api->trigger_inside(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_frame_count(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "frame_count", b.api->frame_count != nullptr)) return;
    const uint64_t r = b.api->frame_count();
    if (!b.end(c)) return;
    c.ret_i64(static_cast<std::int64_t>(r));
}

void s_base_spawn(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "base_spawn", b.api->base_spawn != nullptr)) return;
    InArray<float> a1(b, c, 1, 3, false);
    if (c.trapped()) return;
    const uint32_t r = b.api->base_spawn(static_cast<int32_t>(c.u32(0)), a1.get(), c.f32(2));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_base_moby(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "base_moby", b.api->base_moby != nullptr)) return;
    const uint32_t r = b.api->base_moby(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_base_free(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "base_free", b.api->base_free != nullptr)) return;
    const int32_t r = b.api->base_free(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_vendor_open(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "vendor_open", b.api->vendor_open != nullptr)) return;
    const int r = b.api->vendor_open();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_input_hold(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "input_hold", b.api->input_hold != nullptr)) return;
    b.api->input_hold(static_cast<int>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_hud_rect(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hud_rect", b.api->hud_rect != nullptr)) return;
    b.api->hud_rect(static_cast<int32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)), static_cast<int32_t>(c.u32(2)), static_cast<int32_t>(c.u32(3)), static_cast<uint32_t>(c.u32(4)), static_cast<int32_t>(c.u32(5)));
    if (!b.end(c)) return;
}

void s_hud_text_ex(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hud_text_ex", b.api->hud_text_ex != nullptr)) return;
    InString a5(b, c, 5, false);
    if (c.trapped()) return;
    b.api->hud_text_ex(static_cast<int32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)), static_cast<uint32_t>(c.u32(2)), c.f32(3), static_cast<int32_t>(c.u32(4)), a5.get());
    if (!b.end(c)) return;
}

void s_hud_text_width(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hud_text_width", b.api->hud_text_width != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->hud_text_width(a0.get(), c.f32(1));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_base_hunt(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "base_hunt", b.api->base_hunt != nullptr)) return;
    const int r = b.api->base_hunt(static_cast<uint32_t>(c.u32(0)), static_cast<int>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_light_add(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "light_add", b.api->light_add != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    InArray<float> a1(b, c, 1, 3, false);
    if (c.trapped()) return;
    const int r = b.api->light_add(a0.get(), a1.get(), c.f32(2), c.f32(3));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_base_option(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "base_option", b.api->base_option != nullptr)) return;
    const int r = b.api->base_option(static_cast<uint32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_base_handle(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "base_handle", b.api->base_handle != nullptr)) return;
    const uint32_t r = b.api->base_handle(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_weapons_owned(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "weapons_owned", b.api->weapons_owned != nullptr)) return;
    OutArray<int32_t> a0(b, c, 0, count(c.i32(1), 1), true);
    if (c.trapped()) return;
    const int32_t r = b.api->weapons_owned(a0.get(), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    a0.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_weapon_equip(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "weapon_equip", b.api->weapon_equip != nullptr)) return;
    const int r = b.api->weapon_equip(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_weapon_allow(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "weapon_allow", b.api->weapon_allow != nullptr)) return;
    InArray<int32_t> a0(b, c, 0, count(c.i32(1), 1), true);
    if (c.trapped()) return;
    b.api->weapon_allow(a0.get(), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
}

void s_ammo_fill(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "ammo_fill", b.api->ammo_fill != nullptr)) return;
    const int r = b.api->ammo_fill(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_import_class(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "import_class", b.api->import_class != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->import_class(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_import_spawn(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "import_spawn", b.api->import_spawn != nullptr)) return;
    InArray<float> a1(b, c, 1, 3, false);
    if (c.trapped()) return;
    const uint32_t r = b.api->import_spawn(static_cast<int32_t>(c.u32(0)), a1.get(), c.f32(2));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_import_load(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "import_load", b.api->import_load != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->import_load(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_import_release(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "import_release", b.api->import_release != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->import_release(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_rail_find(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "rail_find", b.api->rail_find != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->rail_find(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_rail(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_rail", b.api->hero_rail != nullptr)) return;
    OutStruct<rac1_rail_info> a0(b, c, 0, true);
    if (c.trapped()) return;
    const int r = b.api->hero_rail(a0.get());
    if (!b.end(c)) return;
    a0.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_rail_point(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "rail_point", b.api->rail_point != nullptr)) return;
    OutArray<float> a2(b, c, 2, 3, true);
    OutArray<float> a3(b, c, 3, 3, true);
    if (c.trapped()) return;
    const int r = b.api->rail_point(static_cast<int32_t>(c.u32(0)), c.f32(1), a2.get(), a3.get());
    if (!b.end(c)) return;
    a2.give(b, c);
    a3.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_rail_enable(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "rail_enable", b.api->rail_enable != nullptr)) return;
    const int r = b.api->rail_enable(static_cast<int32_t>(c.u32(0)), static_cast<int>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_rail_attach(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_rail_attach", b.api->hero_rail_attach != nullptr)) return;
    const int r = b.api->hero_rail_attach(static_cast<int32_t>(c.u32(0)), c.f32(1), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_rail_speed(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "rail_speed", b.api->rail_speed != nullptr)) return;
    const int r = b.api->rail_speed(static_cast<int32_t>(c.u32(0)), c.f32(1));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_item_visit(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "item_visit", b.api->item_visit != nullptr)) return;
    const int r = b.api->item_visit(static_cast<int32_t>(c.u32(0)), static_cast<int>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_fade(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "fade", b.api->fade != nullptr)) return;
    const int r = b.api->fade(static_cast<int32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)), static_cast<int32_t>(c.u32(2)), static_cast<uint32_t>(c.u32(3)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_camera_set(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "camera_set", b.api->camera_set != nullptr)) return;
    InStruct<rac1_camera> a0(b, c, 0, false);
    if (c.trapped()) return;
    const int r = b.api->camera_set(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_camera_release(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "camera_release", b.api->camera_release != nullptr)) return;
    const int r = b.api->camera_release(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hazard_add(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hazard_add", b.api->hazard_add != nullptr)) return;
    InStruct<rac1_hazard> a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->hazard_add(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hazard_set(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hazard_set", b.api->hazard_set != nullptr)) return;
    const int r = b.api->hazard_set(static_cast<int32_t>(c.u32(0)), static_cast<int>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_follow_path(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_follow_path", b.api->object_follow_path != nullptr)) return;
    const int r = b.api->object_follow_path(static_cast<uint32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)), c.f32(2), static_cast<int32_t>(c.u32(3)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_path_at(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_path_at", b.api->object_path_at != nullptr)) return;
    const float r = b.api->object_path_at(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_f32(r);
}

void s_rail_info(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "rail_info", b.api->rail_info != nullptr)) return;
    OutArray<char> a1(b, c, 1, count(c.i32(2), 1), true);
    OutArray<float> a3(b, c, 3, 1, true);
    OutArray<int32_t> a4(b, c, 4, 1, true);
    if (c.trapped()) return;
    const int r = b.api->rail_info(static_cast<int32_t>(c.u32(0)), a1.get(), static_cast<int32_t>(c.u32(2)), a3.get(), a4.get());
    if (!b.end(c)) return;
    a1.give(b, c);
    a3.give(b, c);
    a4.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_fade_active(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "fade_active", b.api->fade_active != nullptr)) return;
    const int r = b.api->fade_active();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_path_find(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "path_find", b.api->path_find != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->path_find(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_path_create(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "path_create", b.api->path_create != nullptr)) return;
    InArray<float> a0(b, c, 0, count(c.i32(1), 3), false);
    if (c.trapped()) return;
    const int32_t r = b.api->path_create(a0.get(), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_bind_path(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_bind_path", b.api->object_bind_path != nullptr)) return;
    InString a1(b, c, 1, false);
    if (c.trapped()) return;
    const int r = b.api->object_bind_path(static_cast<uint32_t>(c.u32(0)), a1.get(), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_bind(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_bind", b.api->object_bind != nullptr)) return;
    InString a1(b, c, 1, false);
    if (c.trapped()) return;
    const int r = b.api->object_bind(static_cast<uint32_t>(c.u32(0)), a1.get(), static_cast<uint32_t>(c.u32(2)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_group_create(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "group_create", b.api->group_create != nullptr)) return;
    InArray<uint32_t> a1(b, c, 1, count(c.i32(2), 1), false);
    if (c.trapped()) return;
    const int32_t r = b.api->group_create(static_cast<uint32_t>(c.u32(0)), a1.get(), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_object_slots(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "object_slots", b.api->object_slots != nullptr)) return;
    OutArray<char> a1(b, c, 1, count(c.i32(2), 1), false);
    if (c.trapped()) return;
    const int32_t r = b.api->object_slots(static_cast<uint32_t>(c.u32(0)), a1.get(), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    a1.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_session_on(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "session_on", b.api->session_on != nullptr)) return;
    const int r = b.api->session_on();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_checkpoint_set(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "checkpoint_set", b.api->checkpoint_set != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int r = b.api->checkpoint_set(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_checkpoint_at(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "checkpoint_at", b.api->checkpoint_at != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, false);
    InString a2(b, c, 2, true);
    if (c.trapped()) return;
    const int r = b.api->checkpoint_at(a0.get(), c.f32(1), a2.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_checkpoint_get(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "checkpoint_get", b.api->checkpoint_get != nullptr)) return;
    OutArray<float> a0(b, c, 0, 3, true);
    OutArray<float> a1(b, c, 1, 1, true);
    OutArray<char> a2(b, c, 2, count(c.i32(3), 1), true);
    if (c.trapped()) return;
    const int32_t r = b.api->checkpoint_get(a0.get(), a1.get(), a2.get(), static_cast<int32_t>(c.u32(3)));
    if (!b.end(c)) return;
    a0.give(b, c);
    a1.give(b, c);
    a2.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_respawn_policy(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "respawn_policy", b.api->respawn_policy != nullptr)) return;
    const int32_t r = b.api->respawn_policy(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_section_load(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "section_load", b.api->section_load != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int r = b.api->section_load(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_section_ready(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "section_ready", b.api->section_ready != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int r = b.api->section_ready(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_section_enter(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "section_enter", b.api->section_enter != nullptr)) return;
    InString a0(b, c, 0, false);
    InString a1(b, c, 1, true);
    if (c.trapped()) return;
    const int r = b.api->section_enter(a0.get(), a1.get(), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_section_unload(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "section_unload", b.api->section_unload != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int r = b.api->section_unload(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_section_current(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "section_current", b.api->section_current != nullptr)) return;
    OutArray<char> a0(b, c, 0, count(c.i32(1), 1), true);
    if (c.trapped()) return;
    const int32_t r = b.api->section_current(a0.get(), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    a0.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_section_policy(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "section_policy", b.api->section_policy != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int32_t r = b.api->section_policy(a0.get(), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_build(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_build", b.api->hero_build != nullptr)) return;
    const int r = b.api->hero_build(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_build_now(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_build_now", b.api->hero_build_now != nullptr)) return;
    const int32_t r = b.api->hero_build_now();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_mode(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_mode", b.api->hero_mode != nullptr)) return;
    const int r = b.api->hero_mode(static_cast<int32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_mode_now(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_mode_now", b.api->hero_mode_now != nullptr)) return;
    const int32_t r = b.api->hero_mode_now();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_boss_set(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "boss_set", b.api->boss_set != nullptr)) return;
    const int r = b.api->boss_set(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_boss_beaten(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "boss_beaten", b.api->boss_beaten != nullptr)) return;
    InString a0(b, c, 0, true);
    if (c.trapped()) return;
    const int32_t r = b.api->boss_beaten(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hud_width(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hud_width", b.api->hud_width != nullptr)) return;
    const int32_t r = b.api->hud_width();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_game_save(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "game_save", b.api->game_save != nullptr)) return;
    const int r = b.api->game_save();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_game_saving(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "game_saving", b.api->game_saving != nullptr)) return;
    const int r = b.api->game_saving();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_board_rule(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "board_rule", b.api->board_rule != nullptr)) return;
    const int32_t r = b.api->board_rule(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_board_return(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "board_return", b.api->board_return != nullptr)) return;
    InArray<float> a0(b, c, 0, 3, true);
    if (c.trapped()) return;
    b.api->board_return(a0.get(), c.f32(1));
    if (!b.end(c)) return;
}

void s_board_fall(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "board_fall", b.api->board_fall != nullptr)) return;
    b.api->board_fall(static_cast<int32_t>(c.u32(0)), c.f32(1));
    if (!b.end(c)) return;
}

void s_board_touching(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "board_touching", b.api->board_touching != nullptr)) return;
    OutArray<uint32_t> a0(b, c, 0, count(c.i32(1), 1), false);
    if (c.trapped()) return;
    const int32_t r = b.api->board_touching(a0.get(), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    a0.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_section_reset(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "section_reset", b.api->section_reset != nullptr)) return;
    InString a0(b, c, 0, false);
    if (c.trapped()) return;
    const int r = b.api->section_reset(a0.get());
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_energy(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_energy", b.api->hero_energy != nullptr)) return;
    const int32_t r = b.api->hero_energy(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_music_track(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "music_track", b.api->music_track != nullptr)) return;
    InString a0(b, c, 0, true);
    if (c.trapped()) return;
    const int32_t r = b.api->music_track(a0.get(), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_pos(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_pos", b.api->moby_pos != nullptr)) return;
    OutArray<float> a1(b, c, 1, 3, false);
    if (c.trapped()) return;
    const int32_t r = b.api->moby_pos(static_cast<uint32_t>(c.u32(0)), a1.get());
    if (!b.end(c)) return;
    a1.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_set_pos(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_set_pos", b.api->moby_set_pos != nullptr)) return;
    InArray<float> a1(b, c, 1, 3, false);
    if (c.trapped()) return;
    b.api->moby_set_pos(static_cast<uint32_t>(c.u32(0)), a1.get(), static_cast<uint32_t>(c.u32(2)));
    if (!b.end(c)) return;
}

void s_moby_yaw(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_yaw", b.api->moby_yaw != nullptr)) return;
    const float r = b.api->moby_yaw(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_f32(r);
}

void s_moby_set_yaw(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_set_yaw", b.api->moby_set_yaw != nullptr)) return;
    b.api->moby_set_yaw(static_cast<uint32_t>(c.u32(0)), c.f32(1));
    if (!b.end(c)) return;
}

void s_moby_state(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_state", b.api->moby_state != nullptr)) return;
    const int32_t r = b.api->moby_state(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_set_state(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_set_state", b.api->moby_set_state != nullptr)) return;
    b.api->moby_set_state(static_cast<uint32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
}

void s_moby_flags(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_flags", b.api->moby_flags != nullptr)) return;
    const uint32_t r = b.api->moby_flags(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_class(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_class", b.api->moby_class != nullptr)) return;
    const uint32_t r = b.api->moby_class(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_uid(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_uid", b.api->moby_uid != nullptr)) return;
    const uint32_t r = b.api->moby_uid(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_has_pvars(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_has_pvars", b.api->moby_has_pvars != nullptr)) return;
    const int32_t r = b.api->moby_has_pvars(static_cast<uint32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_pvar(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_pvar", b.api->moby_pvar != nullptr)) return;
    const uint32_t r = b.api->moby_pvar(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_moby_pvarf(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_pvarf", b.api->moby_pvarf != nullptr)) return;
    const float r = b.api->moby_pvarf(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_f32(r);
}

void s_moby_set_pvar(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_set_pvar", b.api->moby_set_pvar != nullptr)) return;
    b.api->moby_set_pvar(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)), static_cast<uint32_t>(c.u32(2)));
    if (!b.end(c)) return;
}

void s_moby_set_pvarf(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "moby_set_pvarf", b.api->moby_set_pvarf != nullptr)) return;
    b.api->moby_set_pvarf(static_cast<uint32_t>(c.u32(0)), static_cast<uint32_t>(c.u32(1)), c.f32(2));
    if (!b.end(c)) return;
}

void s_hero_state(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_state", b.api->hero_state != nullptr)) return;
    const uint32_t r = b.api->hero_state();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_item(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_item", b.api->hero_item != nullptr)) return;
    const uint32_t r = b.api->hero_item();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_hero_set_health(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "hero_set_health", b.api->hero_set_health != nullptr)) return;
    b.api->hero_set_health(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
}

void s_item_owned(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "item_owned", b.api->item_owned != nullptr)) return;
    const int32_t r = b.api->item_owned(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_item_set_owned(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "item_set_owned", b.api->item_set_owned != nullptr)) return;
    b.api->item_set_owned(static_cast<int32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
}

void s_item_gold(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "item_gold", b.api->item_gold != nullptr)) return;
    const int32_t r = b.api->item_gold(static_cast<int32_t>(c.u32(0)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_item_text_id(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "item_text_id", b.api->item_text_id != nullptr)) return;
    const int32_t r = b.api->item_text_id(static_cast<int32_t>(c.u32(0)), static_cast<int32_t>(c.u32(1)));
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_game_language(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "game_language", b.api->game_language != nullptr)) return;
    const int32_t r = b.api->game_language();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_text_count(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "text_count", b.api->text_count != nullptr)) return;
    const int32_t r = b.api->text_count();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_text_at(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "text_at", b.api->text_at != nullptr)) return;
    OutArray<int32_t> a1(b, c, 1, 1, true);
    OutArray<uint8_t> a2(b, c, 2, count(c.i32(3), 1), false);
    if (c.trapped()) return;
    const int32_t r = b.api->text_at(static_cast<int32_t>(c.u32(0)), a1.get(), a2.get(), static_cast<int32_t>(c.u32(3)));
    if (!b.end(c)) return;
    a1.give(b, c);
    a2.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_text_find(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "text_find", b.api->text_find != nullptr)) return;
    OutArray<uint8_t> a1(b, c, 1, count(c.i32(2), 1), false);
    if (c.trapped()) return;
    const int32_t r = b.api->text_find(static_cast<int32_t>(c.u32(0)), a1.get(), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    a1.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_level_current(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "level_current", b.api->level_current != nullptr)) return;
    const int32_t r = b.api->level_current();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_grind_rail_count(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "grind_rail_count", b.api->grind_rail_count != nullptr)) return;
    const int32_t r = b.api->grind_rail_count();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_grind_rail(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "grind_rail", b.api->grind_rail != nullptr)) return;
    OutArray<float> a1(b, c, 1, 4, true);
    OutArray<int32_t> a2(b, c, 2, 1, true);
    OutArray<float> a3(b, c, 3, count(c.i32(4), 4), false);
    if (c.trapped()) return;
    const int32_t r = b.api->grind_rail(static_cast<int32_t>(c.u32(0)), a1.get(), a2.get(), a3.get(), static_cast<int32_t>(c.u32(4)));
    if (!b.end(c)) return;
    a1.give(b, c);
    a2.give(b, c);
    a3.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_level_path_count(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "level_path_count", b.api->level_path_count != nullptr)) return;
    const int32_t r = b.api->level_path_count();
    if (!b.end(c)) return;
    c.ret_i32(static_cast<std::int32_t>(r));
}

void s_level_path(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "level_path", b.api->level_path != nullptr)) return;
    OutArray<float> a1(b, c, 1, count(c.i32(2), 4), false);
    if (c.trapped()) return;
    const int32_t r = b.api->level_path(static_cast<int32_t>(c.u32(0)), a1.get(), static_cast<int32_t>(c.u32(2)));
    if (!b.end(c)) return;
    a1.give(b, c);
    c.ret_i32(static_cast<std::int32_t>(r));
}

const struct {
    const char *name, *signature;
    rac::script::HostCall fn;
} kServices[] = {
    {"log", "v(i)", s_log},
    {"replaying", "i()", s_replaying},
    {"moby_by_uid", "i(i)", s_moby_by_uid},
    {"moby_spawn", "i(i)", s_moby_spawn},
    {"moby_remove", "v(i)", s_moby_remove},
    {"moby_moved", "v(i)", s_moby_moved},
    {"moby_link", "i(ii)", s_moby_link},
    {"moby_set_link", "v(iii)", s_moby_set_link},
    {"collide_line", "i(iii)", s_collide_line},
    {"hero", "i()", s_hero},
    {"hero_place", "v(if)", s_hero_place},
    {"bolts", "i()", s_bolts},
    {"bolts_add", "v(i)", s_bolts_add},
    {"health", "i()", s_health},
    {"sound", "i(ii)", s_sound},
    {"music", "v(i)", s_music},
    {"smoke", "v(iif)", s_smoke},
    {"hud_text", "v(iiii)", s_hud_text},
    {"camera_position", "v(i)", s_camera_position},
    {"pad_held", "i()", s_pad_held},
    {"pad_pressed", "i()", s_pad_pressed},
    {"random", "i()", s_random},
    {"class_find", "i(i)", s_class_find},
    {"object_spawn", "i(iif)", s_object_spawn},
    {"object_remove", "v(i)", s_object_remove},
    {"object_moby", "i(i)", s_object_moby},
    {"object_of_moby", "i(i)", s_object_of_moby},
    {"object_class", "i(i)", s_object_class},
    {"object_param", "i(iiii)", s_object_param},
    {"object_named", "i(i)", s_object_named},
    {"object_place", "v(iiif)", s_object_place},
    {"object_show", "v(ii)", s_object_show},
    {"object_solid", "v(ii)", s_object_solid},
    {"object_count", "i()", s_object_count},
    {"object_at", "i(i)", s_object_at},
    {"collide_ray", "i(iiiii)", s_collide_ray},
    {"objects_near", "i(ifii)", s_objects_near},
    {"mobys_near", "i(ifiii)", s_mobys_near},
    {"hero_damage", "i(ii)", s_hero_damage},
    {"hit_send", "v(iifi)", s_hit_send},
    {"hit_take", "i(iii)", s_hit_take},
    {"sfx_find", "i(i)", s_sfx_find},
    {"sfx_play", "i(iii)", s_sfx_play},
    {"sfx_stop", "v(i)", s_sfx_stop},
    {"sfx_active", "i(ii)", s_sfx_active},
    {"trigger_find", "i(i)", s_trigger_find},
    {"trigger_inside", "i(i)", s_trigger_inside},
    {"frame_count", "I()", s_frame_count},
    {"base_spawn", "i(iif)", s_base_spawn},
    {"base_moby", "i(i)", s_base_moby},
    {"base_free", "i(i)", s_base_free},
    {"vendor_open", "i()", s_vendor_open},
    {"input_hold", "v(i)", s_input_hold},
    {"hud_rect", "v(iiiiii)", s_hud_rect},
    {"hud_text_ex", "v(iiifii)", s_hud_text_ex},
    {"hud_text_width", "i(if)", s_hud_text_width},
    {"base_hunt", "i(ii)", s_base_hunt},
    {"light_add", "i(iiff)", s_light_add},
    {"base_option", "i(iii)", s_base_option},
    {"base_handle", "i(i)", s_base_handle},
    {"weapons_owned", "i(ii)", s_weapons_owned},
    {"weapon_equip", "i(i)", s_weapon_equip},
    {"weapon_allow", "v(ii)", s_weapon_allow},
    {"ammo_fill", "i(i)", s_ammo_fill},
    {"import_class", "i(i)", s_import_class},
    {"import_spawn", "i(iif)", s_import_spawn},
    {"import_load", "i(i)", s_import_load},
    {"import_release", "i(i)", s_import_release},
    {"rail_find", "i(i)", s_rail_find},
    {"hero_rail", "i(i)", s_hero_rail},
    {"rail_point", "i(ifii)", s_rail_point},
    {"rail_enable", "i(ii)", s_rail_enable},
    {"hero_rail_attach", "i(ifi)", s_hero_rail_attach},
    {"rail_speed", "i(if)", s_rail_speed},
    {"item_visit", "i(ii)", s_item_visit},
    {"fade", "i(iiii)", s_fade},
    {"camera_set", "i(i)", s_camera_set},
    {"camera_release", "i(i)", s_camera_release},
    {"hazard_add", "i(i)", s_hazard_add},
    {"hazard_set", "i(ii)", s_hazard_set},
    {"object_follow_path", "i(iifi)", s_object_follow_path},
    {"object_path_at", "f(i)", s_object_path_at},
    {"rail_info", "i(iiiii)", s_rail_info},
    {"fade_active", "i()", s_fade_active},
    {"path_find", "i(i)", s_path_find},
    {"path_create", "i(ii)", s_path_create},
    {"object_bind_path", "i(iii)", s_object_bind_path},
    {"object_bind", "i(iii)", s_object_bind},
    {"group_create", "i(iii)", s_group_create},
    {"object_slots", "i(iii)", s_object_slots},
    {"session_on", "i()", s_session_on},
    {"checkpoint_set", "i(i)", s_checkpoint_set},
    {"checkpoint_at", "i(ifi)", s_checkpoint_at},
    {"checkpoint_get", "i(iiii)", s_checkpoint_get},
    {"respawn_policy", "i(i)", s_respawn_policy},
    {"section_load", "i(i)", s_section_load},
    {"section_ready", "i(i)", s_section_ready},
    {"section_enter", "i(iii)", s_section_enter},
    {"section_unload", "i(i)", s_section_unload},
    {"section_current", "i(ii)", s_section_current},
    {"section_policy", "i(ii)", s_section_policy},
    {"hero_build", "i(i)", s_hero_build},
    {"hero_build_now", "i()", s_hero_build_now},
    {"hero_mode", "i(ii)", s_hero_mode},
    {"hero_mode_now", "i()", s_hero_mode_now},
    {"boss_set", "i(i)", s_boss_set},
    {"boss_beaten", "i(i)", s_boss_beaten},
    {"hud_width", "i()", s_hud_width},
    {"game_save", "i()", s_game_save},
    {"game_saving", "i()", s_game_saving},
    {"board_rule", "i(i)", s_board_rule},
    {"board_return", "v(if)", s_board_return},
    {"board_fall", "v(if)", s_board_fall},
    {"board_touching", "i(ii)", s_board_touching},
    {"section_reset", "i(i)", s_section_reset},
    {"hero_energy", "i(i)", s_hero_energy},
    {"music_track", "i(ii)", s_music_track},
    {"moby_pos", "i(ii)", s_moby_pos},
    {"moby_set_pos", "v(iii)", s_moby_set_pos},
    {"moby_yaw", "f(i)", s_moby_yaw},
    {"moby_set_yaw", "v(if)", s_moby_set_yaw},
    {"moby_state", "i(i)", s_moby_state},
    {"moby_set_state", "v(ii)", s_moby_set_state},
    {"moby_flags", "i(i)", s_moby_flags},
    {"moby_class", "i(i)", s_moby_class},
    {"moby_uid", "i(i)", s_moby_uid},
    {"moby_has_pvars", "i(i)", s_moby_has_pvars},
    {"moby_pvar", "i(ii)", s_moby_pvar},
    {"moby_pvarf", "f(ii)", s_moby_pvarf},
    {"moby_set_pvar", "v(iii)", s_moby_set_pvar},
    {"moby_set_pvarf", "v(iif)", s_moby_set_pvarf},
    {"hero_state", "i()", s_hero_state},
    {"hero_item", "i()", s_hero_item},
    {"hero_set_health", "v(i)", s_hero_set_health},
    {"item_owned", "i(i)", s_item_owned},
    {"item_set_owned", "v(ii)", s_item_set_owned},
    {"item_gold", "i(i)", s_item_gold},
    {"item_text_id", "i(ii)", s_item_text_id},
    {"game_language", "i()", s_game_language},
    {"text_count", "i()", s_text_count},
    {"text_at", "i(iiii)", s_text_at},
    {"text_find", "i(iii)", s_text_find},
    {"level_current", "i()", s_level_current},
    {"grind_rail_count", "i()", s_grind_rail_count},
    {"grind_rail", "i(iiiii)", s_grind_rail},
    {"level_path_count", "i()", s_level_path_count},
    {"level_path", "i(iii)", s_level_path},
};

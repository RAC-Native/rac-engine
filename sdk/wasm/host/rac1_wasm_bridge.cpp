// A WebAssembly mod as a native plugin (see rac1_wasm_bridge.h). The mod's side: sdk/wasm/rac1_wasm.c.
#include "rac1_wasm_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <rac/script/wasm_host.h>

namespace rac1_wasm {

using rac::script::Call;
using rac::script::Value;

struct ClassRef {
    Bridge::Impl* bridge;
    std::int32_t index;
};

struct Bridge::Impl {
    const rac1_api* api = nullptr;
    rac::script::WasmPlugin plugin;
    bool dead = false;
    std::string error, why;                       // (why: the trap's text, kept for wasm3 until the call ends)
    std::vector<std::vector<std::uint8_t>> args;  // the callbacks' bytes, the innermost last
    std::vector<std::uint8_t>* given = nullptr;   // where a save callback's bytes go
    std::size_t given_max = 0;
    std::vector<std::unique_ptr<ClassRef>> classes;

    void trap(Call& c, const std::string& text) {
        why = text;
        c.trap(why.c_str());
    }
    bool begin(Call& c, const char* name, bool there) {
        if (!there) trap(c, std::string(name) + ": not in this game");
        return there;
    }
    // after the game's service: a callback it called may have failed, and then the mod is stopped here too
    bool end(Call& c) {
        if (dead) c.trap("stopped");
        return !dead;
    }
    bool call(const char* name, const std::vector<Value>& a, std::int32_t* result = nullptr) {
        if (dead) return false;
        const bool ok = plugin.call(name, a, result);
        if (!ok && !dead) {
            dead = true;
            error = plugin.error();
            if (api->log != nullptr) api->log(("stopped: " + error).c_str());
        }
        return ok;
    }
    // with the bytes of what its pointers name
    bool call(const char* name, const std::vector<Value>& a, std::vector<std::uint8_t> bytes, std::int32_t* result = nullptr) {
        if (dead) return false;
        args.push_back(std::move(bytes));
        const bool ok = call(name, a, result);
        args.pop_back();
        return ok;
    }
};

namespace {

// A callback's struct as the mod's side has it (4-byte fields, a string as its offset in these bytes, 0: NULL)
class Bytes {
public:
    Bytes& u32(std::uint32_t v) {
        words_.push_back(v);
        return *this;
    }
    Bytes& i32(std::int32_t v) { return u32(static_cast<std::uint32_t>(v)); }
    Bytes& f32(float v) {
        std::uint32_t b;
        std::memcpy(&b, &v, sizeof b);
        return u32(b);
    }
    Bytes& vec(const float* v) { return f32(v[0]).f32(v[1]).f32(v[2]); }
    Bytes& str(const char* s) {
        if (s != nullptr) strings_.push_back({words_.size(), s});
        return u32(0);
    }
    std::vector<std::uint8_t> done() {
        std::vector<std::uint8_t> out(words_.size() * 4);
        for (const auto& [word, s] : strings_) {
            words_[word] = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), s.begin(), s.end());
            out.push_back(0);
        }
        std::memcpy(out.data(), words_.data(), words_.size() * 4);
        return out;
    }

private:
    std::vector<std::uint32_t> words_;
    std::vector<std::pair<std::size_t, std::string>> strings_;
};

// -- a service's pointers: checked and copied in when made, given back after the game's service --

// the elements of an array `n` long by the mod's count (a negative one: none)
std::size_t count(std::int32_t n, int each) { return n > 0 ? static_cast<std::size_t>(n) * static_cast<std::size_t>(each) : 0; }

std::uint8_t* there(Bridge::Impl& b, Call& c, int n, std::size_t bytes) {
    std::uint8_t* p = c.bytes(n, bytes);
    if (p == nullptr && !c.trapped()) b.trap(c, "argument " + std::to_string(n) + " is not inside the mod's memory");
    return p;
}

void no_null(Bridge::Impl& b, Call& c, int n) {
    if (!c.trapped()) b.trap(c, "argument " + std::to_string(n) + " is NULL");
}

template <class T>
class OutArray {
public:
    OutArray(Bridge::Impl& b, Call& c, int n, std::size_t count, bool null) : n_(n) {
        if (c.u32(n) == 0) {
            null_ = null;
            if (!null && count != 0) no_null(b, c, n);
            return;
        }
        const std::uint8_t* p = there(b, c, n, count * sizeof(T));  // (before the copy is made: its size is the mod's word)
        if (p == nullptr) return;
        v_.resize(count);
        if (count != 0) std::memcpy(v_.data(), p, count * sizeof(T));
    }
    T* get() { return null_ ? nullptr : v_.empty() ? &none_ : v_.data(); }
    void give(Bridge::Impl& b, Call& c) {
        if (v_.empty()) return;
        if (std::uint8_t* p = there(b, c, n_, v_.size() * sizeof(T))) std::memcpy(p, v_.data(), v_.size() * sizeof(T));
    }

private:
    int n_;
    bool null_ = false;
    T none_{};
    std::vector<T> v_;
};

template <class T>
class InArray : public OutArray<T> {
public:
    using OutArray<T>::OutArray;
};

// a struct that starts with the mod's `size`: as much of it as both sides know
template <class T>
class OutStruct {
public:
    OutStruct(Bridge::Impl& b, Call& c, int n, bool null) : n_(n) {
        if (c.u32(n) == 0) {
            null_ = null;
            if (!null) no_null(b, c, n);
            return;
        }
        const std::uint8_t* p = there(b, c, n, 4);
        if (p == nullptr) return;
        std::uint32_t size;
        std::memcpy(&size, p, 4);
        len_ = size == 0 || size > sizeof(T) ? sizeof(T) : size < 4 ? 4 : size;
        p = there(b, c, n, len_);
        if (p == nullptr) {
            len_ = 0;
            return;
        }
        std::memcpy(&v_, p, len_);
        if (size > sizeof(T)) v_.size = sizeof(T);
        size_ = v_.size;
    }
    T* get() { return null_ ? nullptr : &v_; }
    void give(Bridge::Impl& b, Call& c) {
        if (len_ == 0) return;
        std::uint8_t* p = there(b, c, n_, len_);
        if (p == nullptr) return;
        const std::size_t from = v_.size == size_ ? 4 : 0;  // (the size the mod wrote stays, unless the game changed it)
        std::memcpy(p + from, reinterpret_cast<const std::uint8_t*>(&v_) + from, len_ - from);
    }

private:
    int n_;
    bool null_ = false;
    std::size_t len_ = 0;
    std::uint32_t size_ = 0;
    T v_{};
};

template <class T>
class InStruct : public OutStruct<T> {
public:
    using OutStruct<T>::OutStruct;
};

class InString {
public:
    InString(Bridge::Impl& b, Call& c, int n, bool null) {
        if (c.u32(n) == 0) {
            null_ = null;
            if (!null) no_null(b, c, n);
            return;
        }
        const char* s = c.str(n);
        if (s != nullptr) s_ = s;
        else if (!c.trapped()) b.trap(c, "argument " + std::to_string(n) + ": a text with no end inside the mod's memory (4095 bytes at most)");
    }
    const char* get() const { return null_ ? nullptr : s_.c_str(); }

private:
    bool null_ = false;
    std::string s_;
};

#include "rac1_wasm_services.inc"

// -- the services written by hand --

void s_refused(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    const char* s = c.str(0, 64);
    b.trap(c, std::string(s != nullptr ? s : "a service") + ": not for a WebAssembly mod");
}

void s_args(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    const std::vector<std::uint8_t> none, &a = b.args.empty() ? none : b.args.back();
    if (c.u32(1) >= a.size() && !a.empty())
        if (std::uint8_t* p = there(b, c, 0, a.size())) std::memcpy(p, a.data(), a.size());
    c.ret_i32(static_cast<std::int32_t>(a.size()));
}

void s_give(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (b.given == nullptr || c.u32(1) > b.given_max) return b.trap(c, "a save of more bytes than it was given room for");
    if (const std::uint8_t* p = there(b, c, 0, c.u32(1))) b.given->assign(p, p + c.u32(1));
}

void s_abi(Call& c) { c.ret_i32(static_cast<std::int32_t>(static_cast<Bridge::Impl*>(c.user)->api->abi)); }

// -- rac1_math: the host's C library for a mod's (sdk/wasm/libc): the values a native plugin gets --
using F1 = float (*)(float);
using D1 = double (*)(double);
using F2 = float (*)(float, float);
using D2 = double (*)(double, double);
template <F1 fn> void m_f1(Call& c) { c.ret_f32(fn(c.f32(0))); }
template <D1 fn> void m_d1(Call& c) { c.ret_f64(fn(c.f64(0))); }
template <F2 fn> void m_f2(Call& c) { c.ret_f32(fn(c.f32(0), c.f32(1))); }
template <D2 fn> void m_d2(Call& c) { c.ret_f64(fn(c.f64(0), c.f64(1))); }

void m_format(Call& c) {  // (out, cap, value, letter, flags, width, precision)
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    const std::int32_t conv = c.i32(3), flags = c.i32(4), width = c.i32(5), prec = c.i32(6);
    if (conv == 0 || std::strchr("fFeEgGaA", conv) == nullptr || width > 4096 || prec > 4096) return b.trap(c, "a float's format out of reason");
    std::string f = "%";
    for (int k = 0; k < 5; ++k)
        if ((flags & (1 << k)) != 0) f += "-+ #0"[k];
    f += "*.*";
    f += static_cast<char>(conv);
    const int n = std::snprintf(nullptr, 0, f.c_str(), width, prec, c.f64(2));
    std::string t(static_cast<std::size_t>(n) + 1, 0);
    std::snprintf(t.data(), t.size(), f.c_str(), width, prec, c.f64(2));
    const std::size_t room = count(c.i32(1), 1), some = std::min(room, t.size());
    if (some != 0)
        if (std::uint8_t* p = there(b, c, 0, some)) {
            std::memcpy(p, t.data(), some);
            p[some - 1] = 0;
        }
    c.ret_i32(n);
}
void m_parse(Call& c) {  // (text, used, single)
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    const InString s(b, c, 0, false);
    if (c.trapped()) return;
    char* end = nullptr;
    const double v = c.i32(2) != 0 ? static_cast<double>(std::strtof(s.get(), &end)) : std::strtod(s.get(), &end);
    const std::int32_t used = static_cast<std::int32_t>(end - s.get());
    if (std::uint8_t* p = there(b, c, 1, 4)) std::memcpy(p, &used, 4);
    c.ret_f64(v);
}

const struct {
    const char *name, *signature;
    rac::script::HostCall fn;
} kMath[] = {
#define M1(n) {#n "f", "f(f)", m_f1<::n##f>}, {#n, "F(F)", m_d1<::n>},
#define M2(n) {#n "f", "f(ff)", m_f2<::n##f>}, {#n, "F(FF)", m_d2<::n>},
    M1(sin) M1(cos) M1(tan) M1(asin) M1(acos) M1(atan) M1(exp) M1(log) M1(log2) M1(log10) M1(round)
    M2(atan2) M2(pow) M2(fmod) M2(hypot) M2(fmax) M2(fmin)
#undef M1
#undef M2
    {"_format", "i(iiFiiii)", m_format},
    {"_parse", "F(iii)", m_parse},
};

// a native class whose callbacks call the mod's
void class_spawn(void* user, std::uint32_t obj, const rac1_spawn* s) {
    const ClassRef& r = *static_cast<ClassRef*>(user);
    r.bridge->call("rac1w_class_spawn", {r.index, obj},
                   Bytes().u32(32).vec(s->pos).f32(s->yaw).str(s->params).i32(s->placed).i32(s->index).done());
}
void class_update(void* user, std::uint32_t obj) {
    const ClassRef& r = *static_cast<ClassRef*>(user);
    r.bridge->call("rac1w_class_update", {r.index, obj});
}
void class_hit(void* user, std::uint32_t obj, const rac1_hit* h) {
    const ClassRef& r = *static_cast<ClassRef*>(user);
    std::vector<std::uint8_t> v(sizeof *h);
    std::memcpy(v.data(), h, sizeof *h);
    r.bridge->call("rac1w_class_hit", {r.index, obj}, std::move(v));
}
void class_remove(void* user, std::uint32_t obj) {
    const ClassRef& r = *static_cast<ClassRef*>(user);
    r.bridge->call("rac1w_class_remove", {r.index, obj});
}

void s_class_define(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "class_define", b.api->class_define != nullptr)) return;
    InString name(b, c, 1, false);
    if (c.trapped()) return;
    b.classes.push_back(std::make_unique<ClassRef>(ClassRef{&b, c.i32(0)}));
    rac1_class_def d{};
    d.size = sizeof d;
    d.name = name.get();
    d.user = b.classes.back().get();
    d.spawn = class_spawn;  // (always: the object's state is made and freed with them)
    d.remove = class_remove;
    d.update = c.i32(2) != 0 ? class_update : nullptr;
    d.hit = c.i32(3) != 0 ? class_hit : nullptr;  // (a class without one leaves its hits to who asks for them)
    const int r = b.api->class_define(&d);
    if (b.end(c)) c.ret_i32(r);
}

void s_music_track_now(Call& c) {
    Bridge::Impl& b = *static_cast<Bridge::Impl*>(c.user);
    if (!b.begin(c, "music_track_now", b.api->music_track_now != nullptr)) return;
    const char* s = b.api->music_track_now();
    const std::size_t cap = count(c.i32(1), 1);
    if (s != nullptr && cap != 0) {
        const std::string t = std::string(s).substr(0, cap - 1);
        if (std::uint8_t* p = there(b, c, 0, t.size() + 1)) std::memcpy(p, t.c_str(), t.size() + 1);
    }
    c.ret_i32(s != nullptr);
}

// -- rac1_mod's callbacks (user: the bridge) --
Bridge::Impl& of(void* user) { return *static_cast<Bridge::Impl*>(user); }

std::uint32_t save_by(Bridge::Impl& b, const char* name, std::uint8_t* buf, std::uint32_t cap) {
    std::vector<std::uint8_t> got;
    b.given = &got;
    b.given_max = cap;
    const bool ok = b.call(name, {cap});
    b.given = nullptr;
    if (!ok) return 0;
    if (!got.empty()) std::memcpy(buf, got.data(), got.size());
    return static_cast<std::uint32_t>(got.size());
}
void load_by(Bridge::Impl& b, const char* name, const std::uint8_t* data, std::uint32_t size) {
    b.call(name, {data != nullptr ? 1 : 0}, data != nullptr ? std::vector<std::uint8_t>(data, data + size) : std::vector<std::uint8_t>());
}

void cb_level_start(void* u, const rac1_level_info* l) {
    of(u).call("rac1w_level_start", {}, Bytes().i32(l->level).i32(l->slot).str(l->level_id).i32(l->mine).i32(l->objects).done());
}
void cb_level_end(void* u) { of(u).call("rac1w_level_end", {}); }
void cb_frame(void* u) { of(u).call("rac1w_frame", {}); }
void cb_hud(void* u) { of(u).call("rac1w_hud", {}); }
void cb_camera(void* u) { of(u).call("rac1w_camera", {}); }
int cb_object_update(void* u, std::uint32_t moby, std::int32_t uid, std::int32_t cls) {
    std::int32_t r = 0;
    return of(u).call("rac1w_object_update", {moby, uid, cls}, &r) ? r : 0;
}
void cb_new_game(void* u) { of(u).call("rac1w_new_game", {}); }
std::uint32_t cb_save(void* u, std::uint8_t* buf, std::uint32_t cap) { return save_by(of(u), "rac1w_save", buf, cap); }
void cb_load(void* u, const std::uint8_t* data, std::uint32_t size) { load_by(of(u), "rac1w_load", data, size); }
void cb_test(void* u, const char* text, std::uint64_t frame) { of(u).call("rac1w_test", {frame}, Bytes().str(text).done()); }
void cb_shutdown(void* u) { of(u).call("rac1w_shutdown", {}); }
void cb_trigger(void* u, std::int32_t index, const char* name, std::int32_t inside) {
    of(u).call("rac1w_trigger", {index, inside}, Bytes().str(name).done());
}
void cb_respawn(void* u, const rac1_respawn* r) {
    of(u).call("rac1w_respawn", {}, Bytes().u32(28).u32(r->count).str(r->checkpoint).vec(r->pos).f32(r->yaw).done());
}
std::uint32_t cb_session_save(void* u, std::uint8_t* buf, std::uint32_t cap) { return save_by(of(u), "rac1w_session_save", buf, cap); }
void cb_session_load(void* u, const std::uint8_t* data, std::uint32_t size) { load_by(of(u), "rac1w_session_load", data, size); }
void cb_section_leave(void* u, const char* name) { of(u).call("rac1w_section_leave", {}, Bytes().str(name).done()); }
void cb_section_enter(void* u, const char* name, const char* entry) {
    of(u).call("rac1w_section_enter", {}, Bytes().str(name).str(entry).done());
}
void cb_rail(void* u, std::int32_t rail, const char* name, std::int32_t event) {
    of(u).call("rac1w_rail", {rail, event}, Bytes().str(name).done());
}
void cb_boss(void* u, const char* name, std::int32_t cls, std::uint32_t obj, std::int32_t event) {
    of(u).call("rac1w_boss", {cls, obj, event}, Bytes().str(name).done());
}

}  // namespace

Bridge::Bridge() : impl_(std::make_unique<Impl>()) {}
Bridge::~Bridge() = default;

bool Bridge::load(std::vector<std::uint8_t> wasm, const rac1_api* api) {
    impl_->api = api;
    std::vector<rac::script::HostFn> fns;
    for (const auto& s : kServices) fns.push_back({"rac1", s.name, s.signature, s.fn, impl_.get()});
    for (const auto& s : kMath) fns.push_back({"rac1_math", s.name, s.signature, s.fn, impl_.get()});
    fns.push_back({"rac1", "_refused", "v(i)", s_refused, impl_.get()});
    fns.push_back({"rac1", "_args", "i(ii)", s_args, impl_.get()});
    fns.push_back({"rac1", "_give", "v(ii)", s_give, impl_.get()});
    fns.push_back({"rac1", "_abi", "i()", s_abi, impl_.get()});
    fns.push_back({"rac1", "class_define", "i(iiii)", s_class_define, impl_.get()});
    fns.push_back({"rac1", "music_track_now", "i(ii)", s_music_track_now, impl_.get()});
    if (!impl_->plugin.load(std::move(wasm), fns, 1024 * 1024)) {
        impl_->dead = true;
        impl_->error = impl_->plugin.error();
        return false;
    }
    return true;
}

unsigned Bridge::abi() {
    std::int32_t r = 0;
    return impl_->call("rac1w_abi", {}, &r) ? static_cast<unsigned>(r) : 0;
}

int Bridge::main(rac1_mod* mod) {
    std::int32_t r = -1;
    if (!impl_->call("rac1w_main", {}, &r)) return -1;
    if (r != 0) return r;
    *mod = rac1_mod{};
    mod->size = sizeof *mod;
    mod->user = impl_.get();
    std::int32_t k = 0;
    const auto has = [&] {
        std::int32_t v = 0;
        return impl_->call("rac1w_has", {k++}, &v) && v != 0;
    };
    // (the order of rac1_mod's fields, as rac1_wasm.c's CALLBACKS)
#define RAC1W_CALLBACK(name) mod->name = has() ? cb_##name : nullptr
    RAC1W_CALLBACK(level_start);
    RAC1W_CALLBACK(level_end);
    RAC1W_CALLBACK(frame);
    RAC1W_CALLBACK(hud);
    RAC1W_CALLBACK(camera);
    RAC1W_CALLBACK(object_update);
    RAC1W_CALLBACK(new_game);
    RAC1W_CALLBACK(save);
    RAC1W_CALLBACK(load);
    RAC1W_CALLBACK(test);
    RAC1W_CALLBACK(shutdown);
    RAC1W_CALLBACK(trigger);
    RAC1W_CALLBACK(respawn);
    RAC1W_CALLBACK(session_save);
    RAC1W_CALLBACK(session_load);
    RAC1W_CALLBACK(section_leave);
    RAC1W_CALLBACK(section_enter);
    RAC1W_CALLBACK(rail);
    RAC1W_CALLBACK(boss);
#undef RAC1W_CALLBACK
    return impl_->dead ? -1 : 0;
}

bool Bridge::stopped() const { return impl_->dead; }
const std::string& Bridge::error() const { return impl_->error; }
std::uint64_t Bridge::most_steps() const { return impl_->plugin.most_steps(); }

}  // namespace rac1_wasm

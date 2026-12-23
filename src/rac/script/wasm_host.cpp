// Mod code as WebAssembly (see wasm_host.h), on wasm3.
#include <rac/script/wasm_host.h>

#include <rac/script/wasm_meter.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

#include <wasm3.h>

namespace rac::script {

struct CallAccess {
    static void setup(Call& c, std::uint64_t* sp, bool has_ret, std::uint8_t* mem, std::size_t size, void* user) {
        c.sp_ = sp;
        c.has_ret_ = has_ret;
        c.first_ = has_ret ? 1 : 0;  // (wasm3's raw calls: the result's slot first, then the arguments, 64 bits each)
        c.mem_ = mem;
        c.mem_size_ = size;
        c.user = user;
    }
    static const char* trap(const Call& c) { return c.trap_; }
};

float Call::f32(int n) const {
    float f;
    const std::uint64_t v = arg(n);
    std::memcpy(&f, &v, sizeof f);
    return f;
}

double Call::f64(int n) const {
    double d;
    const std::uint64_t v = arg(n);
    std::memcpy(&d, &v, sizeof d);
    return d;
}

std::uint8_t* Call::bytes(int n, std::size_t len) const {
    const std::uint64_t off = u32(n);
    if (mem_ == nullptr || off + len > mem_size_) return nullptr;
    return mem_ + off;
}

const char* Call::str(int n, std::size_t max) const {
    const std::uint64_t off = u32(n);
    if (mem_ == nullptr || off >= mem_size_) return nullptr;
    const std::size_t room = static_cast<std::size_t>(std::min<std::uint64_t>(mem_size_ - off, max));
    return std::memchr(mem_ + off, 0, room) != nullptr ? reinterpret_cast<const char*>(mem_ + off) : nullptr;
}

void Call::set_ret(std::uint64_t v) {
    if (has_ret_) sp_[0] = v;
}

void Call::ret_f32(float v) {
    std::uint32_t b;
    std::memcpy(&b, &v, sizeof b);
    set_ret(b);
}

struct WasmPlugin::Impl {
    IM3Environment env = nullptr;
    IM3Runtime runtime = nullptr;
    std::vector<std::uint8_t> bytes;
    std::vector<HostFn> services;  // (kept: their addresses are the raw calls' user data)
    bool loaded = false;           // (set only when the whole load succeeded: has() and call() refuse before)
    Limits limits;
    IM3Global fuel = nullptr;      // (the step counter; null: none put in)
    bool off = false;
    std::uint64_t used = 0;
    ~Impl() {
        if (runtime != nullptr) m3_FreeRuntime(runtime);  // (frees the loaded module too)
        if (env != nullptr) m3_FreeEnvironment(env);
    }
};

namespace {
const void* trampoline(IM3Runtime runtime, IM3ImportContext ctx, std::uint64_t* sp, void* mem) {
    const HostFn* h = static_cast<const HostFn*>(ctx->userdata);
    std::uint32_t size = 0;
    std::uint8_t* base = m3_GetMemory(runtime, &size, 0);
    (void)mem;
    Call c;
    CallAccess::setup(c, sp, !h->signature.empty() && h->signature[0] != 'v', base, size, h->user);
    h->fn(c);
    return CallAccess::trap(c);  // (null: m3Err_none)
}
}  // namespace

WasmPlugin::WasmPlugin() : impl_(std::make_unique<Impl>()) {}
WasmPlugin::~WasmPlugin() = default;

namespace {
void set_fuel(IM3Global g, std::uint64_t steps) {
    M3TaggedValue v{};
    v.type = c_m3Type_i64;
    v.value.i64 = steps;
    m3_SetGlobal(g, &v);
}
std::int64_t fuel_left(IM3Global g) {
    M3TaggedValue v{};
    v.type = c_m3Type_i64;
    m3_GetGlobal(g, &v);
    return static_cast<std::int64_t>(v.value.i64);
}
}  // namespace

bool WasmPlugin::load(std::vector<std::uint8_t> wasm, const std::vector<HostFn>& services, std::uint32_t stack_bytes) {
    Limits l;
    l.stack_bytes = stack_bytes;
    return load(std::move(wasm), services, l);
}

bool WasmPlugin::load(std::vector<std::uint8_t> wasm, const std::vector<HostFn>& services, const Limits& limits) {
    impl_ = std::make_unique<Impl>();
    error_.clear();
    impl_->limits = limits;
    const std::uint32_t stack_bytes = limits.stack_bytes;
    if (limits.steps_per_call > 0) {
        Metered m;
        std::string why;
        if (limits.steps_at_load > static_cast<std::uint64_t>(INT64_MAX) || limits.steps_per_call > static_cast<std::uint64_t>(INT64_MAX) ||
            !meter_module(wasm, static_cast<std::int64_t>(limits.steps_at_load), &m, &why)) {
            error_ = limits.name + ": " + (why.empty() ? std::string("limits too large") : why);
            return false;
        }
        wasm = std::move(m.wasm);
    }
    impl_->bytes = std::move(wasm);
    impl_->services = services;
    impl_->env = m3_NewEnvironment();
    impl_->runtime = impl_->env != nullptr ? m3_NewRuntime(impl_->env, stack_bytes, nullptr) : nullptr;
    if (impl_->runtime == nullptr) {
        error_ = "the interpreter could not start";
        return false;
    }
    IM3Module module = nullptr;
    M3Result r = m3_ParseModule(impl_->env, &module, impl_->bytes.data(), static_cast<std::uint32_t>(impl_->bytes.size()));
    if (r == m3Err_none) {
        r = m3_LoadModule(impl_->runtime, module);
        if (r != m3Err_none) m3_FreeModule(module);
    }
    if (r != m3Err_none) {
        error_ = std::string("not a module it can run: ") + r;
        return false;
    }
    for (const HostFn& h : impl_->services) {
        r = m3_LinkRawFunctionEx(module, h.module.c_str(), h.name.c_str(), h.signature.c_str(), trampoline, &h);
        if (r != m3Err_none && r != m3Err_functionLookupFailed) {  // (a service the module does not import: fine)
            error_ = "service " + h.module + "." + h.name + ": " + r;
            return false;
        }
    }
    // an import nobody gave: refused now, not at its first call (wasm3 compiles lazily)
    r = m3_CompileModule(module);
    if (r != m3Err_none) {
        error_ = std::string("it imports what the game does not give: ") + r;
        return false;
    }
    if (limits.steps_per_call > 0) {
        impl_->fuel = m3_FindGlobal(module, kFuelExport);
        if (impl_->fuel == nullptr || m3_GetGlobalType(impl_->fuel) != c_m3Type_i64) {
            error_ = limits.name + ": the step counter is missing after the load";
            return false;
        }
    }
    // the start function, now (wasm3 would run it at the first lookup), within the load's steps
    r = m3_RunStart(module);
    if (impl_->fuel != nullptr) {
        const std::int64_t left = fuel_left(impl_->fuel);
        impl_->used = static_cast<std::uint64_t>(static_cast<std::int64_t>(limits.steps_at_load) - left);
        if (left < 0) {
            error_ = limits.name + ": its start function used up its " + std::to_string(limits.steps_at_load) + " steps";
            return false;
        }
    }
    if (r != m3Err_none) {
        error_ = limits.name + ": its start function failed: " + r;
        return false;
    }
    impl_->loaded = true;
    return true;
}

bool WasmPlugin::has(const char* name) const {
    IM3Function f = nullptr;
    return impl_->loaded && m3_FindFunction(&f, impl_->runtime, name) == m3Err_none;
}

bool WasmPlugin::call(const char* name, const std::vector<std::int32_t>& args, std::int32_t* result) {
    error_.clear();
    if (impl_->off) {
        error_ = impl_->limits.name + " is off: it ran out of its " + std::to_string(impl_->limits.steps_per_call) + " steps earlier";
        return false;
    }
    IM3Function f = nullptr;
    if (!impl_->loaded || m3_FindFunction(&f, impl_->runtime, name) != m3Err_none) {
        error_ = std::string("no export ") + name;
        return false;
    }
    if (m3_GetArgCount(f) != args.size()) {
        error_ = std::string(name) + ": takes " + std::to_string(m3_GetArgCount(f)) + " arguments";
        return false;
    }
    // the export's own types: wasm3 reads each argument and writes the result by them, so only i32 ones are called here
    // (an i64 or f64 would be read from, or written into, a 32-bit slot of ours)
    for (std::uint32_t i = 0; i < m3_GetArgCount(f); ++i) {
        if (m3_GetArgType(f, i) != c_m3Type_i32) {
            error_ = std::string(name) + ": its arguments are not all i32";
            return false;
        }
    }
    if (m3_GetRetCount(f) > 1 || (m3_GetRetCount(f) == 1 && m3_GetRetType(f, 0) != c_m3Type_i32)) {
        error_ = std::string(name) + ": its result is not an i32";
        return false;
    }
    std::vector<const void*> ptrs;
    for (const std::int32_t& a : args) ptrs.push_back(&a);
    if (impl_->fuel != nullptr) set_fuel(impl_->fuel, impl_->limits.steps_per_call);
    M3Result r = m3_Call(f, static_cast<std::uint32_t>(ptrs.size()), ptrs.data());
    if (impl_->fuel != nullptr) {
        const std::int64_t left = fuel_left(impl_->fuel);
        impl_->used = static_cast<std::uint64_t>(static_cast<std::int64_t>(impl_->limits.steps_per_call) - left);
        if (r != m3Err_none && left < 0) {
            impl_->off = true;
            error_ = impl_->limits.name + " used up its " + std::to_string(impl_->limits.steps_per_call) + " steps in " + name +
                     " and is off for the rest of the match";
            return false;
        }
    }
    if (r != m3Err_none) {
        M3ErrorInfo info;
        m3_GetErrorInfo(impl_->runtime, &info);
        error_ = std::string(name) + ": " + r + (info.message != nullptr && *info.message ? std::string(" (") + info.message + ")" : "");
        return false;
    }
    if (result != nullptr && m3_GetRetCount(f) == 1) {
        const void* rp[1] = {result};
        m3_GetResults(f, 1, rp);
    }
    return true;
}

bool WasmPlugin::off() const { return impl_->off; }
std::uint64_t WasmPlugin::steps_used() const { return impl_->used; }

std::uint8_t* WasmPlugin::memory(std::uint32_t* size) const {
    return impl_->runtime != nullptr ? m3_GetMemory(impl_->runtime, size, 0) : nullptr;
}

}  // namespace rac::script

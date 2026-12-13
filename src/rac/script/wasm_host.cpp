// Mod code as WebAssembly (see wasm_host.h), on wasm3.
#include <rac/script/wasm_host.h>

#include <rac/script/wasm_meter.h>

#include <algorithm>
#include <cstring>

#include <wasm3.h>
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
extern "C" {
#include <m3_env.h>  // (the module's most pages, which wasm3.h does not give)
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace {
thread_local std::uint64_t* t_left = nullptr;  // the running module's steps left (none running: not counted)
thread_local std::uintptr_t t_entry = 0;       // where this thread's stack was when the first module was entered
constexpr std::uintptr_t kNativeStack = 512 * 1024;

std::uintptr_t stack_here() {
#if defined(__GNUC__)
    return reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
#else
    volatile char c = 0;
    return reinterpret_cast<std::uintptr_t>(&c);
#endif
}
}  // namespace

// wasm3's hook, before every call (CMakeLists.txt puts its own definition aside): the module's steps are counted here, and
// the interpreter's own use of the thread's stack (its calls nest on it; the module's stack alone does not bound that)
extern "C" M3Result m3_Yield(void) {
    if (t_left == nullptr) return m3Err_none;
    if (*t_left == 0) return "it ran too long (a loop that never ends?)";
    --*t_left;
    if (const std::uintptr_t here = stack_here(); here < t_entry && t_entry - here > kNativeStack) return "its calls go too deep";  // (the stack grows down)
    return m3Err_none;
}

namespace rac::script {

struct CallAccess {
    static void setup(Call& c, std::uint64_t* sp, bool has_ret, int args, IM3Runtime runtime, void* user) {
        c.sp_ = sp;
        c.has_ret_ = has_ret;
        // (wasm3's raw calls: the result's slot first, then the arguments, 64 bits each)
        for (int k = 0; k < args; ++k) c.args_[k] = sp[(has_ret ? 1 : 0) + k];
        c.runtime_ = runtime;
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

void Call::memory(std::uint8_t** base, std::size_t* size) const {
    std::uint32_t n = 0;
    *base = m3_GetMemory(static_cast<IM3Runtime>(runtime_), &n, 0);
    *size = n;
}

std::uint8_t* Call::bytes(int n, std::size_t len) const {
    std::uint8_t* base;
    std::size_t size;
    memory(&base, &size);
    const std::uint64_t off = u32(n);
    if (base == nullptr || off > size || len > size - off) return nullptr;
    return base + off;
}

const char* Call::str(int n, std::size_t max) const {
    std::uint8_t* base;
    std::size_t size;
    memory(&base, &size);
    const std::uint64_t off = u32(n);
    if (base == nullptr || off >= size) return nullptr;
    const std::size_t room = static_cast<std::size_t>(std::min<std::uint64_t>(size - off, max));
    return std::memchr(base + off, 0, room) != nullptr ? reinterpret_cast<const char*>(base + off) : nullptr;
}

void Call::set_ret(std::uint64_t v) {
    if (has_ret_) sp_[0] = v;
}

void Call::ret_f32(float v) {
    std::uint32_t b;
    std::memcpy(&b, &v, sizeof b);
    set_ret(b);
}

void Call::ret_f64(double v) {
    std::uint64_t b;
    std::memcpy(&b, &v, sizeof b);
    set_ret(b);
}

Value::Value(float v) : type(F32), bits(0) { std::memcpy(&bits, &v, sizeof v); }

struct WasmPlugin::Impl {
    IM3Environment env = nullptr;
    IM3Runtime runtime = nullptr;
    std::vector<std::uint8_t> bytes;
    std::vector<HostFn> services;  // (kept: their addresses are the raw calls' user data)
    std::uint64_t steps = kSteps, left = 0, most = 0;
    int depth = 0;  // (calls of the host's under way)
    bool loaded = false;           // (set only when the whole load succeeded: has() and call() refuse before)
    ~Impl() {
        if (runtime != nullptr) m3_FreeRuntime(runtime);  // (frees the loaded module too)
        if (env != nullptr) m3_FreeEnvironment(env);
    }
};

// One entry into the module from the host: its steps counted until the end, the game's other modules' kept apart
struct WasmPlugin::Run {
    explicit Run(Impl& i) : impl(i), before(t_left) {
        if (before == nullptr) t_entry = stack_here();
        if (impl.depth++ == 0) impl.left = impl.steps;
        t_left = &impl.left;
    }
    ~Run() {
        if (--impl.depth == 0) impl.most = std::max(impl.most, impl.steps - impl.left);
        t_left = before;
    }
    Run(const Run&) = delete;
    Run& operator=(const Run&) = delete;
    Impl& impl;
    std::uint64_t* before;
};

void WasmPlugin::budget(std::uint64_t steps) { impl_->steps = steps; }
std::uint64_t WasmPlugin::most_steps() const { return impl_->most; }

namespace {
// the arguments a signature names ("i(iif)": 3)
int args_of(const std::string& signature) {
    const std::size_t a = signature.find('('), b = signature.find(')');
    return a == std::string::npos || b == std::string::npos || b < a ? -1 : static_cast<int>(b - a - 1);
}

const void* trampoline(IM3Runtime runtime, IM3ImportContext ctx, std::uint64_t* sp, void* mem) {
    const HostFn* h = static_cast<const HostFn*>(ctx->userdata);
    (void)mem;
    Call c;
    CallAccess::setup(c, sp, h->signature[0] != 'v', args_of(h->signature), runtime, h->user);
    h->fn(c);
    return CallAccess::trap(c);  // (null: m3Err_none)
}
}  // namespace

WasmPlugin::WasmPlugin() : impl_(std::make_unique<Impl>()) {}
WasmPlugin::~WasmPlugin() = default;

bool WasmPlugin::load(std::vector<std::uint8_t> wasm, const std::vector<HostFn>& services, std::uint32_t stack_bytes,
                      std::uint32_t memory_bytes) {
    impl_ = std::make_unique<Impl>();
    error_.clear();
    impl_->bytes = std::move(wasm);
    if (std::string why; !meter_loops(impl_->bytes, why)) {
        error_ = "not a module it can run: " + why;
        return false;
    }
    impl_->services = services;
    for (const HostFn& h : services) {
        const int n = args_of(h.signature);
        if (n < 0 || n > Call::kMaxArgs || h.fn == nullptr) {
            error_ = "service " + h.module + "." + h.name + ": a bad signature " + h.signature;
            return false;
        }
    }
    impl_->env = m3_NewEnvironment();
    impl_->runtime = impl_->env != nullptr ? m3_NewRuntime(impl_->env, stack_bytes, nullptr) : nullptr;
    if (impl_->runtime == nullptr) {
        error_ = "the interpreter could not start";
        return false;
    }
    IM3Module module = nullptr;
    M3Result r = m3_ParseModule(impl_->env, &module, impl_->bytes.data(), static_cast<std::uint32_t>(impl_->bytes.size()));
    if (r == m3Err_none) {
        const std::uint32_t most = memory_bytes / 65536, asked = module->memoryInfo.maxPages;
        if (module->memoryInfo.initPages > most) {
            error_ = "it needs " + std::to_string(module->memoryInfo.initPages * 64ull) + " KB of memory, " + std::to_string(most * 64ull) + " at most";
            m3_FreeModule(module);
            return false;
        }
        module->memoryInfo.maxPages = asked != 0 ? std::min(asked, most) : most;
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
    const Run run(*impl_);  // (a start function of the module's runs here)
    r = m3_CompileModule(module);
    if (r != m3Err_none) {
        error_ = std::string("it imports what the game does not give: ") + r;
        return false;
    }
    impl_->loaded = true;
    return true;
}

bool WasmPlugin::has(const char* name) const {
    IM3Function f = nullptr;
    return impl_->loaded && m3_FindFunction(&f, impl_->runtime, name) == m3Err_none;
}

bool WasmPlugin::call(const char* name, const std::vector<Value>& args, std::int32_t* result) {
    error_.clear();
    IM3Function f = nullptr;
    if (!impl_->loaded || m3_FindFunction(&f, impl_->runtime, name) != m3Err_none) {
        error_ = std::string("no export ") + name;
        return false;
    }
    if (m3_GetArgCount(f) != args.size()) {
        error_ = std::string(name) + ": takes " + std::to_string(m3_GetArgCount(f)) + " arguments";
        return false;
    }
    // the export's own types: wasm3 reads each argument and writes the result by them (an i64 or f64 would be read from, or
    // written into, a 32-bit slot of ours)
    for (std::uint32_t i = 0; i < m3_GetArgCount(f); ++i) {
        const M3ValueType want = args[i].type == Value::I32 ? c_m3Type_i32 : args[i].type == Value::I64 ? c_m3Type_i64 : c_m3Type_f32;
        if (m3_GetArgType(f, i) != want) {
            error_ = std::string(name) + ": argument " + std::to_string(i) + " is of another type";
            return false;
        }
    }
    if (m3_GetRetCount(f) > 1 || (m3_GetRetCount(f) == 1 && m3_GetRetType(f, 0) != c_m3Type_i32)) {
        error_ = std::string(name) + ": its result is not an i32";
        return false;
    }
    std::vector<const void*> ptrs;
    for (const Value& a : args) ptrs.push_back(&a.bits);
    const Run run(*impl_);
    M3Result r = m3_Call(f, static_cast<std::uint32_t>(ptrs.size()), ptrs.data());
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

std::uint8_t* WasmPlugin::memory(std::uint32_t* size) const {
    return impl_->runtime != nullptr ? m3_GetMemory(impl_->runtime, size, 0) : nullptr;
}

}  // namespace rac::script

#pragma once
// rac/script/wasm_host.h — mod code as WebAssembly: a module loaded into an interpreter, its imports answered by the game's
// services, its exports called as the game's callbacks (docs/modding.md, section 5, step M7). The same tables as the
// native plugins' (sdk/profiles/<game>_mod.h): an import's module name is the profile ("rac1"), its name the service's
// ("log", "random", "hud_text" ...). Sandboxed: the module sees its own memory only; every pointer it passes is an offset
// in that memory, checked against its size before the host reads or writes it (a bad one traps the call, never the game).
// Deterministic: an interpreter (wasm3), no host clock, no threads, nothing the module can reach but the services given.
// The services are the game's to give, as HostFn: rac1's whole table is sdk/wasm/host's.
// A module opt-in: no game builds it until it names `script` in RAC_GAME_MODULES. Needs the game's target m3 (wasm3).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rac::script {

// What a host function sees of one call: its arguments by index (0 the first), its result, the module's memory. A service may
// call the module again before it returns (a spawn runs its class's callback): the arguments were copied at the call's start,
// and bytes() looks the memory up each time, as a nested call may grow it and so move it. A pointer from bytes() or str() is
// good only until the next call into the module.
class Call {
public:
    static constexpr int kMaxArgs = 16;  // (a service with more is refused at load)

    std::int32_t i32(int n) const { return static_cast<std::int32_t>(arg(n)); }
    std::uint32_t u32(int n) const { return static_cast<std::uint32_t>(arg(n)); }
    std::int64_t i64(int n) const { return static_cast<std::int64_t>(arg(n)); }
    float f32(int n) const;
    double f64(int n) const;
    // `len` bytes at the module's offset in argument n, or null when they are not all inside its memory (then trap())
    std::uint8_t* bytes(int n, std::size_t len) const;
    // the zero-terminated string at the offset in argument n (at most `max` bytes), or null when it runs out of memory
    const char* str(int n, std::size_t max = 4096) const;
    void ret_i32(std::int32_t v) { set_ret(static_cast<std::uint32_t>(v)); }
    void ret_i64(std::int64_t v) { set_ret(static_cast<std::uint64_t>(v)); }
    void ret_f32(float v);
    void ret_f64(double v);
    // ends the call with an error: the module's call fails with `why` (kept by the caller until then), the game goes on
    void trap(const char* why) { trap_ = why; }
    bool trapped() const { return trap_ != nullptr; }

    void* user = nullptr;  // the HostFn's
private:
    friend struct CallAccess;
    std::uint64_t arg(int n) const { return n >= 0 && n < kMaxArgs ? args_[n] : 0; }
    void memory(std::uint8_t** base, std::size_t* size) const;
    void set_ret(std::uint64_t v);
    std::uint64_t* sp_ = nullptr;
    std::uint64_t args_[kMaxArgs] = {};
    bool has_ret_ = false;
    void* runtime_ = nullptr;
    const char* trap_ = nullptr;
};

using HostCall = void (*)(Call&);

// A service the module may import: module "rac1", name "log", signature in wasm3's form ("v(i)": no result, one i32;
// "i(ii)", "f(f)", "v(iiii)" ...; a pointer is an i32 offset)
struct HostFn {
    std::string module, name, signature;
    HostCall fn = nullptr;
    void* user = nullptr;
};

// An argument of an export's, with its wasm type
struct Value {
    enum Type { I32, I64, F32 } type;
    std::uint64_t bits;
    Value(std::int32_t v) : type(I32), bits(static_cast<std::uint32_t>(v)) {}
    Value(std::uint32_t v) : type(I32), bits(v) {}
    Value(std::uint64_t v) : type(I64), bits(v) {}
    Value(float v);
};

class WasmPlugin {
public:
    // The steps a call from the host may take (a step: a function called or a loop gone round, wasm_meter.h), nested calls
    // into the same module counted with the outermost: one past them fails, "it ran too long". A second or so of this
    // interpreter; not a bound on time: one step may be a service's work, or a copy of the whole memory.
    // Its calls may nest as deep as 512 KB of the calling thread's stack ("its calls go too deep"): a safety net whose depth
    // depends on the build, unlike the steps.
    static constexpr std::uint64_t kSteps = 100'000'000;

    WasmPlugin();
    ~WasmPlugin();
    WasmPlugin(const WasmPlugin&) = delete;
    WasmPlugin& operator=(const WasmPlugin&) = delete;

    // Loads the module (its bytes, kept by the plugin) and links the services it imports; an import the game does not
    // give fails the load (error() says which). `stack_bytes`: the interpreter's stack; `memory_bytes`: the most memory the
    // module may have (one that declares more is refused, one that grows past it is told no).
    bool load(std::vector<std::uint8_t> wasm, const std::vector<HostFn>& services, std::uint32_t stack_bytes = 64 * 1024,
              std::uint32_t memory_bytes = 64 * 1024 * 1024);
    // Whether the module exports `name` (a callback it gives)
    bool has(const char* name) const;
    // Calls the export `name` (one whose arguments' types are not `args`', or whose result is not an i32, is refused); false
    // (error() says why: a trap, a missing export) when it fails. `result` gets its i32 result when it has one. A service may
    // call this while the module is running (a nested call).
    bool call(const char* name, const std::vector<Value>& args = {}, std::int32_t* result = nullptr);
    const std::string& error() const { return error_; }
    void budget(std::uint64_t steps);   // instead of kSteps, from the next call
    std::uint64_t most_steps() const;   // the most a call has taken so far
    // The module's memory (for a host that gives it data, as the save callback's bytes)
    std::uint8_t* memory(std::uint32_t* size) const;

private:
    struct Impl;
    struct Run;
    std::unique_ptr<Impl> impl_;
    std::string error_;
};

}  // namespace rac::script

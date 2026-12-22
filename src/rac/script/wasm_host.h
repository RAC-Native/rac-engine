#pragma once
// rac/script/wasm_host.h — mod code as WebAssembly: a module loaded into an interpreter, its imports answered by the game's
// services, its exports called as the game's callbacks (docs/modding.md, section 5, step M7). The same tables as the
// native plugins' (sdk/profiles/<game>_mod.h): an import's module name is the profile ("rac1"), its name the service's
// ("log", "random", "hud_text" ...). Sandboxed: the module sees its own memory only; every pointer it passes is an offset
// in that memory, checked against its size before the host reads or writes it (a bad one traps the call, never the game).
// Deterministic: an interpreter (wasm3), no host clock, no threads, nothing the module can reach but the services given.
// A first form (a prototype): the services are the game's to give, as HostFn; a game's profile table comes later.
// Time-limited: a call that runs out of steps (Limits) fails and turns the plugin off.
// A module opt-in: no game builds it until it names `script` in RAC_GAME_MODULES. Needs the game's target m3 (wasm3).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rac::script {

// What a host function sees of one call: its arguments by index (0 the first), its result, the module's memory
class Call {
public:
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
    // ends the call with an error: the module's call fails with `why`, the game goes on
    void trap(const char* why) { trap_ = why; }

    void* user = nullptr;  // the HostFn's
private:
    friend struct CallAccess;
    std::uint64_t arg(int n) const { return sp_[first_ + n]; }
    void set_ret(std::uint64_t v);
    std::uint64_t* sp_ = nullptr;
    int first_ = 0;
    bool has_ret_ = false;
    std::uint8_t* mem_ = nullptr;
    std::size_t mem_size_ = 0;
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

// The time limit (rac/script/wasm_meter.h): a call may run `steps_per_call` steps (about one an instruction, the same count on
// every machine); one that runs out traps, and the plugin is off from then on: every later call refused, its error naming
// `name`. The start function, if any, runs at load with `steps_at_load`. 0: no counter put in (the module runs as it came:
// for tests only).
struct Limits {
    std::string name = "the mod";       // (in the messages: the mod's folder)
    std::uint32_t stack_bytes = 64 * 1024;
    std::uint64_t steps_per_call = 2'000'000;  // (a few ms in wasm3 on a PC: a frame's callback uses far less)
    std::uint64_t steps_at_load = 20'000'000;
};

class WasmPlugin {
public:
    WasmPlugin();
    ~WasmPlugin();
    WasmPlugin(const WasmPlugin&) = delete;
    WasmPlugin& operator=(const WasmPlugin&) = delete;

    // Loads the module (its bytes, kept by the plugin) and links the services it imports; an import the game does not
    // give fails the load (error() says which). `stack_bytes`: the interpreter's stack.
    bool load(std::vector<std::uint8_t> wasm, const std::vector<HostFn>& services, const Limits& limits);
    // (the default limits, this stack)
    bool load(std::vector<std::uint8_t> wasm, const std::vector<HostFn>& services, std::uint32_t stack_bytes = 64 * 1024);
    // Whether the module exports `name` (a callback it gives)
    bool has(const char* name) const;
    // Calls the export `name` with i32 arguments (an export with another type of argument or result is refused); false (error() says why: a trap, a missing export) when it fails.
    // `result` gets its i32 result when it has one.
    bool call(const char* name, const std::vector<std::int32_t>& args = {}, std::int32_t* result = nullptr);
    const std::string& error() const { return error_; }
    // Whether it ran out of steps and is off (every call refused until the next load)
    bool off() const;
    // The steps the last call (or the load's start function) used
    std::uint64_t steps_used() const;
    // The module's memory (for a host that gives it data, as the save callback's bytes)
    std::uint8_t* memory(std::uint32_t* size) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string error_;
};

}  // namespace rac::script

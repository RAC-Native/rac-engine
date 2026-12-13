#pragma once
// sdk/wasm/host/rac1_wasm_bridge.h — a WebAssembly mod as one more native plugin (docs/modding.md, section 5): the game gives
// it the table it gives any plugin and gets a filled rac1_mod back, so nothing else in the game knows the mod is wasm. Compiled
// by the game, with the engine's module `script`. A service's pointers are offsets in the mod's memory, checked and copied; a
// mod that fails (a trap, a bad pointer, a service it cannot have) is stopped: its later callbacks do nothing, the game goes on.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <rac1_mod.h>

namespace rac1_wasm {

class Bridge {
public:
    Bridge();
    ~Bridge();
    Bridge(const Bridge&) = delete;
    Bridge& operator=(const Bridge&) = delete;

    // The module `wasm`, its imports answered by `api` (kept: it must outlive the bridge). False: error() says why
    bool load(std::vector<std::uint8_t> wasm, const rac1_api* api);
    unsigned abi();               // rac1_mod_abi's (0: it failed)
    // rac1_mod_main's place: its result, `mod` filled with callbacks that lead here (the bridge must outlive their calls)
    int main(rac1_mod* mod);
    bool stopped() const;         // a call failed: the mod does nothing any more
    const std::string& error() const;
    std::uint64_t most_steps() const;  // the most steps a callback took (wasm_host.h: kSteps ends one that goes on)

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace rac1_wasm

# sdk: what a mod's code is written against (docs/modding.md, sections 3, 4 "L4" and 6)

- `profiles/<game>_mod.h`, `profiles/<game>_mod.cmake`: a game's own SDK, its C ABI and its CMake helper, as the game ships
  them to modders. A game's `sdk/` folder forwards here once it takes this module of the engine (`${RAC1_SDK}` keeps naming a
  folder that has `rac1_mod.cmake`, so no mod's CMakeLists.txt changes).
- `profiles/<game>_mod.baseline`: the entries of the game's two tables, in order, at the version the user's no-regression
  rule fixed (rac1: ABI 19, 2026-12-10). `tools/checks/sdk_baseline.py` fails when the header loses, moves or renames one:
  the tables only grow at their end.
- `wasm/`: the same header for a mod compiled to WebAssembly (docs/modding.md, section 5): `wasm/build.sh mod.wasm mod.c`.
  The mod's source does not change; the raw memory and the files are not there. `wasm/host/` is the game's side. Both are
  written from the header by `tools/sdk/wasm_bindings.py`: run it after a change to `profiles/rac1_mod.h`.
- (later) `rac_mod.h`: the common table every game fills (handles, `PlayerId` / `ViewId`, no addresses).

`profiles/rac1_mod.h` and `profiles/rac1_mod.cmake` are rac1-native-game's `sdk/rac1_mod.h` and `sdk/rac1_mod.cmake` at
native/1.0 `39677a71` (main `cb99b233`: the same blobs), copied unchanged. Daino's Arena's plugin built with
`RAC1_SDK=<engine>/sdk/profiles` is byte-identical to the one built with rac1's own `sdk/` (docs/compat.md, M2).

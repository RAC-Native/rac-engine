# Third-party notices

The engine's own code is MIT, Daino Selvatico ([LICENSE](LICENSE)). These parts come from elsewhere:

- `src/rac/platform/ctx_switch.h`, `coroutine_x86_64.S`, `coroutine_aarch64.S` (the hand-written coroutine switch,
  `RAC_KNOB_COROUTINE` 1): taken in stage A1 from rac1-native-game (native/1.0 c49b96ba), which adapted them from
  [rac2-native-game](https://github.com/RAC-Native/rac2-native-game) (`src/platform/`, commit 2af0c6b; MIT,
  © 2026 rac2-native contributors; that project's `src/platform/` derives from rac1-native-game's).
- `third_party/monocypher/` (`monocypher.c`, `monocypher.h`, `LICENCE.md`): [Monocypher](https://monocypher.org) 4.0.2
  (git `0d85f98c9d9b0227e42cf795cb527dff372b40a4`, the tag `4.0.2` of github.com/LoupVaillant/Monocypher), unchanged.
  Dual-licensed BSD-2-Clause or CC0-1.0 (`LICENCE.md`): © 2017-2023 Loup Vaillant, 2017-2019 Michael Savage, 2017-2023
  Fabio Scotoni. Used by `rac::net`'s encryption (`src/rac/net/crypto.cpp`; docs/online.md section 9.10).
- wasm3 ([github.com/wasm3/wasm3](https://github.com/wasm3/wasm3), v0.5.0, commit 6b8bcb1e; MIT, © 2019 Steven Massey,
  Volodymyr Shymanskyy): the interpreter under `rac::script`. Not in this repository: a game that uses the module makes its
  target `m3`; `tests/script` fetches it at that commit.

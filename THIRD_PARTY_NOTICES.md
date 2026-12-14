# Third-party notices

The engine's own code is MIT, Daino Selvatico ([LICENSE](LICENSE)). These parts come from elsewhere:

- `src/rac/platform/ctx_switch.h`, `coroutine_x86_64.S`, `coroutine_aarch64.S` (the hand-written coroutine switch,
  `RAC_KNOB_COROUTINE` 1): taken in stage A1 from rac1-native-game (native/1.0 c49b96ba), which adapted them from
  [rac2-native-game](https://github.com/RAC-Native/rac2-native-game) (`src/platform/`, commit 2af0c6b; MIT,
  © 2026 rac2-native contributors; that project's `src/platform/` derives from rac1-native-game's).
- wasm3 ([github.com/wasm3/wasm3](https://github.com/wasm3/wasm3), v0.5.0, commit 6b8bcb1e; MIT, © 2019 Steven Massey,
  Volodymyr Shymanskyy): the interpreter under `rac::script`. Not in this repository: a game that uses the module makes its
  target `m3`; `tests/script` fetches it at that commit.
- `src/rac/sound/989snd` (`rac::sound`): the 989snd sound driver reimplemented by the OpenGOAL project
  ([jak-project](https://github.com/open-goal/jak-project), commit efb21c3e; ISC, © 2021 - 2024 Ziemas), adapted by rac1 and rac3
  (its README.md; the licence beside it).

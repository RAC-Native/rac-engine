# Third-party notices

The engine's own code is MIT, RAC-Native contributors ([LICENSE](LICENSE), [CREDITS.md](CREDITS.md)). These parts come from elsewhere:

- `src/rac/platform/ctx_switch.h`, `coroutine_x86_64.S`, `coroutine_aarch64.S` (the hand-written coroutine switch,
  `RAC_KNOB_COROUTINE` 1): taken in stage A1 from rac1-native-game (native/1.0 c49b96ba), which adapted them from
  [rac2-native-game](https://github.com/RAC-Native/rac2-native-game) (`src/platform/`, commit 2af0c6b; MIT,
  © 2026 rac2-native contributors; that project's `src/platform/` derives from rac1-native-game's).
- `src/rac/sound/989snd` (`rac::sound`): the 989snd sound driver reimplemented by the OpenGOAL project
  ([jak-project](https://github.com/open-goal/jak-project), commit efb21c3e; ISC, © 2021 - 2024 Ziemas), adapted by rac1 and rac3
  (its README.md; the licence beside it).
- `third_party/monocypher/` (`monocypher.c`, `monocypher.h`, `LICENCE.md`): [Monocypher](https://monocypher.org) 4.0.2
  (git `0d85f98c9d9b0227e42cf795cb527dff372b40a4`, the tag `4.0.2` of github.com/LoupVaillant/Monocypher), unchanged.
  Dual-licensed BSD-2-Clause or CC0-1.0 (`LICENCE.md`): © 2017-2023 Loup Vaillant, 2017-2019 Michael Savage, 2017-2023
  Fabio Scotoni. Used by `rac::net`'s encryption (`src/rac/net/crypto.cpp`; docs/online.md section 9.10).
- `third_party/stb/stb_truetype.h`: Sean Barrett's [stb_truetype](https://github.com/nothings/stb) 1.28, unchanged (SHA-256
  `428cfe93520f2aed...`). Public domain or MIT, © 2017 Sean Barrett (both texts at the file's end). Used by `rac::glyphs`, only on our own
  font files.
- wasm3 ([github.com/wasm3/wasm3](https://github.com/wasm3/wasm3), v0.5.0, commit 6b8bcb1e; MIT, © 2019 Steven Massey,
  Volodymyr Shymanskyy): the interpreter under `rac::script`. Not in this repository: a game that uses the module makes its
  target `m3`; `tests/script` fetches it at that commit.
- The GS memory swizzle tables (block, column and pixel layouts of PSMCT32 / PSMCT16 / PSMT8 / PSMT4 ...) in
  `src/rac/gs/gs_replica.cpp`, and in the `gs_emu` forms (`src/rac/ps2/forms/gs_emu/rac1/gs_memory.cpp`,
  `src/rac/ps2/forms/gs_emu/rac3/gs_emu.cpp`) on the branches that carry them: the tables of the GS User's Manual as
  [OpenGOAL](https://github.com/open-goal/jak-project) has them in `common/texture/texture_conversion.h`
  (ISC, © 2020-2026 OpenGOAL Team). The licence:

  > ISC License
  >
  > Copyright (c) 2020-2026 OpenGOAL Team
  >
  > Permission to use, copy, modify, and/or distribute this software for any
  > purpose with or without fee is hereby granted, provided that the above
  > copyright notice and this permission notice appear in all copies.
  >
  > THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
  > WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
  > MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
  > ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
  > WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
  > ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
  > OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

# Third-party notices

The engine's own code is MIT, Daino Selvatico ([LICENSE](LICENSE)). These parts come from elsewhere:

- `src/rac/platform/ctx_switch.h`, `coroutine_x86_64.S`, `coroutine_aarch64.S` (the hand-written coroutine switch,
  `RAC_KNOB_COROUTINE` 1): taken in stage A1 from rac1-native-game (native/1.0 c49b96ba), which adapted them from
  [rac2-native-game](https://github.com/RAC-Native/rac2-native-game) (`src/platform/`, commit 2af0c6b; MIT,
  © 2026 rac2-native contributors; that project's `src/platform/` derives from rac1-native-game's).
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

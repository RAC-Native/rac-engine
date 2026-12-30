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

## Optional texture packs

The builds that enable `rac::texture_packs` use the following libraries. Include their notices with distributions.

### [xxHash](https://github.com/Cyan4973/xxHash/tree/v0.8.3)

```
xxHash Library
Copyright (c) 2012-2021 Yann Collet
All rights reserved.

BSD 2-Clause License (https://www.opensource.org/licenses/bsd-license.php)

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice, this
  list of conditions and the following disclaimer.

* Redistributions in binary form must reproduce the above copyright notice, this
  list of conditions and the following disclaimer in the documentation and/or
  other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### [miniz](https://github.com/richgel999/miniz/tree/3.0.2)

```
Copyright 2013-2014 RAD Game Tools and Valve Software
Copyright 2010-2014 Rich Geldreich and Tenacious Software LLC

All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

### [bcdec](https://github.com/iOrange/bcdec/tree/80859ed3b7afb1c527a2a99d70c61457bea72d0c)

```
Copyright (c) 2022 Sergii Kudlai

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### [lodepng](https://github.com/lvandeve/lodepng/tree/0578571cf6c37ac59df9a8a3796d7bdb4eeeaa0e)

```
LodePNG version 20261207

Copyright (c) 2005-2027 Lode Vandevenne

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

    1. The origin of this software must not be misrepresented; you must not
    claim that you wrote the original software. If you use this software
    in a product, an acknowledgment in the product documentation would be
    appreciated but is not required.

    2. Altered source versions must be plainly marked as such, and must not be
    misrepresented as being the original software.

    3. This notice may not be removed or altered from any source
    distribution.
```

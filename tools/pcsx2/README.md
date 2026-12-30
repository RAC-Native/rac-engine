# Texture name census

Developer experiment for the [pack study](../../docs/pcsx2-packs.md). No game build uses these files by
default. Keep inputs and output outside source control. Use original setup assets and Python 3.9+ with
NumPy 1.20+ and the xxHash shared library providing XXH3. From the engine root, under the usual run lock
and scratch profile, for example on Linux, put these commands in the run script.

```sh
python3 tools/pcsx2/test_census.py
python3 tools/pcsx2/census.py "$PACK1" "$OUT/rac1.tsv" --glyphs \
    --mrp "$ASSETS1/generated/mrp" --levels "$ASSETS1/disc/levels"
python3 tools/pcsx2/census.py "$PACK2" "$OUT/rac2.tsv" --glyphs --mrp "$ASSETS2/generated/mrp"
```

Each pack argument is the actual replacements directory (any case, descendants included) or the serial
zip. Only names are read. Point the tool at one pack per run. It does not infer a game's serial, install a
mod or load replacement art. Choose new TSV filenames in an existing scratch directory. The WAD scan uses the engine's
Python decompressor and can take a minute. For a second disc, point `--mrp` at a separate export.

* TSV names omit the extension. Source, kind and index identify a record. First and last are inclusive
  mip indices. Multiple names are alternatives because the original range depends on the draw. A dash
  records a missing or unsupported surface. The match flag requires a complete normalized name.
* The summary counts one record once in the first matching category. Distinct names and partial
  matches are explained in the study. `--glyphs` searches only the two observed extents on distinct
  256×128 T8 effect sheets. Glyph rows identify the first matching in-bounds origin per sheet and key
  as `entry@x,y`. They are diagnostics, outside the full-surface counts. A successful window says
  nothing about whether a particular draw uses that crop.
* Static inputs are T8 with a 256-entry CT32 CSM1 palette. The shared reader normalizes both MRPT
  layouts to CSM1. RAC1's two PIF2 blocks per armor, sky, effects, particles and billboard bases and
  RAC2's MRPS skies are handled separately. A short lower level ends the usable chain. Interpret a
  zero count cautiously if the supplied directory contains no tables.

## Optional live GS sample

Use a disposable copy of the engine that includes the pack module and the matching patch.
For the RAC1 same-region control, also set `RAC_PACK_CHAINS` to a separate file for each run.
Each line gives the single-level key and successively longer prefixes of one T8 binding, followed
by `/N` for the expected number of additional levels (MXL limited to three, less the starting
level). Each possible starting level before the last gets a line. Compare the first
and last keys against the same pack on lines containing N + 1 keys. Count distinct first keys that also occur in the separate decode trace.
This samples the first use of each TEX0, MIPTBP1 and MXL combination. It skips null bindings
and does not record later overwrites or claim that the emulator sampled every level.

1. In the scratch engine, `git apply --check tools/pcsx2/trace.patch` then `git apply tools/pcsx2/trace.patch`.
   This adds calls only at the two GS implementations used by RAC1 and RAC2.
2. Build the game against that copy under the build lock. On little-endian Linux use
   `-DRAC_ENGINE_DIR=<scratch-engine> -DCMAKE_CXX_STANDARD_LIBRARIES=-l:libxxhash.so.0`
   with the game's usual CMake configuration. Keep the matching engine tools available to RAC2's
   generated-source check. Targets tested are `rac1-native` and `rac2-boot`.
3. Set `RAC_PACK_TRACE` to a new writable scratch file **per process**. Run headless, mods disabled,
   with scratch XDG, save and card directories. Compare RAC1 with `RAC1_MRP=0` and `1`. For RAC2
   compare `RAC2_RENDERER=gs` and `mrp` with `RAC2_GPU_GS=1`. Verify that the process produced a trace.
   The trace contains a name, TEX0 and TEXA in hex. No pixels are logged.
4. Repeat the census with `--trace <file>` for each run. Each trace counts a distinct name once, with
   new hits relative to all earlier sources. In GS rows the index is TEX0 and the nominal size comes
   from its exponents. A trace can also be compared alone. Discard the scratch build after use.

The trace samples fresh GS decodes and selected T8 CLAMP draws, including some cache hits. It sees one
level at a time. It does not recover the emulator's mip settings, the history of the CLUT or ownership
of GPU targets. CSM2, nonzero CSA and unknown formats are reported as unsupported. The independent
RAC1 modern chain can bypass the draw hook. A native array loaded directly from MRPT need never reach
the GS at all. The diagnostic deliberately has no texture substitution path.

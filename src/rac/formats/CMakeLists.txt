# src/rac/formats: decoders of the games' files that were the same in RAC3 and Deadlocked, namespace rac::formats:
#   rac/formats/wad_lz.{h,cpp}        the "WAD" LZ77 stream (rac2's too)
#   rac/formats/level_core.{h,cpp}    a level's core: classes, textures. Each game's level container gives the three blobs
#   rac/formats/mrp_textures.{h,cpp}  the MRPT texture files (rac1's layout; rac2's has its own, not this)
#   rac/formats/world_asset.{h,cpp}   the MRPW world files (namespace rac::mrpw)
#   rac/formats/tie_class.{h,cpp}     a tie class from a level's data (RAC2's, RAC3's, Deadlocked's), from the disc or memory
#   rac/formats/shrub_class.{h,cpp}   a shrub class, as the ties
#   rac/formats/terrain.{h,cpp}       the ground's chunks, as the ties
#   rac/formats/moby_class.{h,cpp}    a moby class (an armor's mesh, a gadget's), as the ties
#   rac/formats/sky.{h,cpp}          a sky: its shells and textures
#   rac/formats/sound_bank.{h,cpp}   the samples of a 989snd bank, a sample as a VAG file (all four games')
# Opt-in. tests/formats compares them with a game's own copies on its levels.
rac_engine_add_module(formats SOURCES wad_lz.cpp level_core.cpp mrp_textures.cpp world_asset.cpp tie_class.cpp shrub_class.cpp terrain.cpp moby_class.cpp sky.cpp sound_bank.cpp)

# src/rac/level: a game's level as the native renderers' scene (docs/native-level.md): what stands between the game's data and
# rac/scene. Plain C++, no game header. Opt-in (RAC_ENGINE_OPT_IN_MODULES).
#   rac/level/mesh_builder.{h,cpp}   the files' classes (rac/formats) as meshes, textures in arrays by size
#   rac/level/colour_table.{h,cpp}   the level's table of colours, kept up with the game's lighting
#   rac/level/gc_level.{h,cpp}       the level and the view read from the tables RAC2, RAC3 and Deadlocked keep in memory
#   rac/level/world_frames.h         the frames on their way from the game's thread to the one that draws
#   rac/level/level_drawer.{h,cpp}   the level and its frames on a rac::gpu::Device
#   rac/level/gc_mobys.{h,cpp}       their mobys: the classes' models, a frame's objects from the game's records, on the device
#   rac/level/gc_sky.{h,cpp}         their sky: its shells as meshes, how each is turned in a frame, on the device
#   rac/level/gc_particles.{h,cpp}   their particles: the pool's records as the effect renderer's quads, on the device
#   rac/level/gc_quads.{h,cpp}       RAC3's round shadows and the quads its code draws one at a time, for the same renderer
#   rac/level/gc_sea.{h,cpp}         RAC3's sea: its waves as the surface renderer's triangles, for any view, on the device
#   rac/level/gc_pools.{h,cpp}       RAC3's pools of lava and sludge: their strips and moving pictures, for the same renderer
#   rac/level/casters.{h,cpp}        the level and its mobys in the sun's maps: their models for it, a frame's casters, on the device
#   rac/level/gc_casters.{h,cpp}     which mobys cast that the view does not take, in the pose they were last drawn with
rac_engine_add_module(level SOURCES mesh_builder.cpp colour_table.cpp gc_level.cpp level_drawer.cpp gc_mobys.cpp gc_sky.cpp gc_particles.cpp gc_quads.cpp gc_sea.cpp gc_pools.cpp casters.cpp gc_casters.cpp DEPS rac::scene rac::formats)

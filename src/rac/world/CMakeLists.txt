# src/rac/world: the games' shared world (docs/world.md): facts, the flags a game keeps in its save rows (a level's doors,
# items, mobys gone for good), harvested from the game's memory each frame, merged by a rule per row, written back into the
# save row and into the loaded level's working copy. No game address, no network: the game describes its rows, the host
# links the store to rac::net's Progress when there is a session (world_net.h, header-only).
rac_engine_add_module(world SOURCES facts.cpp)

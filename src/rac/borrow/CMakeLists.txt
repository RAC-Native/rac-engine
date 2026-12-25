# src/rac/borrow: another installed game's content in this one (docs/other-games.md), namespace rac::borrow:
#   rac/borrow/level_disc.{h,cpp}  the levels of any of the four games' discs, one reader
#   rac/borrow/borrow.{h,cpp}      a content's id, a mod's "borrows", the store that answers them and its cache
#   borrow_tool.cpp                rac-borrow (target rac_borrow_tool, built only when asked for): what a disc has, and its fingerprints
# Opt-in. No knob: no game uses it yet.
rac_engine_add_module(borrow SOURCES level_disc.cpp borrow.cpp DEPS rac::games rac::formats rac::io PRIVATE_DEPS rac::content rac::platform)
if(TARGET rac_borrow)
    add_executable(rac_borrow_tool EXCLUDE_FROM_ALL ${CMAKE_CURRENT_SOURCE_DIR}/borrow_tool.cpp)
    target_link_libraries(rac_borrow_tool PRIVATE rac::borrow rac::platform)
    set_target_properties(rac_borrow_tool PROPERTIES OUTPUT_NAME rac-borrow)
endif()

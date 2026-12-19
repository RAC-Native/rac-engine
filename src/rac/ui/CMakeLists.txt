# src/rac/ui: the mouse in the games' own menus (docs/menu-pointer.md): the pointer's samples and the window's mapping to the
# menu's canvas (pointer.h), the items a menu registers as it draws them and what the pointer does to them (menu.h), the
# cursor's picture (cursor.h). No window library, no GPU and no game address: the host feeds it, each game applies it.
rac_engine_add_module(ui SOURCES cursor.cpp menu.cpp pointer.cpp)

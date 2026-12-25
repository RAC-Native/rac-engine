# src/rac/ps2_card: PS2 memory cards as files (docs/ps2-card.md): a raw card image, PCSX2's folder card and a host folder behind
# one interface, and a game's saves moved between them from the command line (transfer.h). R&C1's library (src/formats/ps2_card),
# its code apart from the namespace; the game's own memory card, as the running game sees it, is rac/ps2/memcard.h.
# Host code: no EE memory, no game address. Opt-in (RAC_ENGINE_OPT_IN_MODULES), no knob.
rac_engine_add_module(ps2_card SOURCES card.cpp card_image.cpp ecc.cpp folder_card.cpp product_dir.cpp transfer.cpp PRIVATE_DEPS rac::platform)

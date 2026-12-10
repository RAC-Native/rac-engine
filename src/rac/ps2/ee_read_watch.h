// rac/ps2/ee_read_watch.h (A5): rac3's (56bb808), its ee_memory only (RAC_PS2_EE_SESSION unset).
// Testing (<PREFIX>READ_WATCH=<lo>-<hi>,.. in hex): the game's reads of those ranges of EE memory noted with the host's call stack
// (rac/ps2/ee_memory.cpp); kept out of ee_memory.h, which the generated code includes.
#pragma once
#include <rac/ps2/ns.h>

namespace RAC_PS2_NS {

// the phase the next reads are noted in (0 the update, 1 the draw frame: src/render/view_widen.cpp)
void ee_read_watch_phase(int phase);
// the read sites to stderr (the host, at exit): phase, the 16-byte line, the host's return addresses as offsets in the binary
void ee_read_watch_report();
// nothing noted from now on (<PREFIX>ACCESS_MAP_TO=<frame>: the host)
void ee_read_watch_stop();
// (M24) any of the watches or the access map on: the host's readers of memory then go through ee_read, so the watches see them
bool ee_read_watch_any();

}  // namespace RAC_PS2_NS

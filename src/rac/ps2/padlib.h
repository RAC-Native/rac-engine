// rac/ps2/padlib.h (group padlib): the host's stand-ins for libpad and libmtap, Sony's controller libraries. On the PS2 libpad talks
// to the IOP's padman (servers 0x80000100 / 0x80000101), which writes each port's state by DMA into a 256-byte buffer the EE gave
// scePadPortOpen; libmtap to mtapman (0x80000900), the multitap. The host stands in at the calls: port 0 slot 0 holds a DualShock 2
// whose state the host sets (pad_host_set), every other port and slot is empty, and there is no multitap. A game's own libpad.h
// includes this and may go on declaring the stand-ins, each with the address it stands in for (what its generators read).
#pragma once

#include <cstdint>

#include <rac/ps2/ns.h>

namespace RAC_PS2_NS {

// sceMtapInit(): 1
int32_t mtap_init();
// sceMtapPortOpen(port): 1
int32_t mtap_port_open(int32_t port);
// sceMtapGetConnection(port): 1 when a multitap is plugged in the port; 0 (none)
int32_t mtap_get_connection(int32_t port);

// scePadInit(mode): 1
int32_t pad_init(int32_t mode);
// scePadPortOpen(port, slot, buffer): 1 (the buffer, 64-byte aligned, is padman's: not written)
int32_t pad_port_open(int32_t port, int32_t slot, uint32_t buffer);
// scePadGetState(port, slot): 6 (stable) for the host's pad, 0 (disconnected) elsewhere
int32_t pad_get_state(int32_t port, int32_t slot);
// scePadGetReqState(port, slot): 0 (complete: the host's requests are done at once)
int32_t pad_get_req_state(int32_t port, int32_t slot);
// scePadInfoMode(port, slot, term, offs): term 1 (the current ID) and 2 (the current extended ID): 7,
// a DualShock 2 in analog mode; term 3 (the extended offset): 0; term 4 (the ID table): 2 entries with offs -1, then
// 4 (digital), 7 (analog)
int32_t pad_info_mode(int32_t port, int32_t slot, int32_t term, int32_t offs);
// scePadSetMainMode(port, slot, offs, lock): 1
int32_t pad_set_main_mode(int32_t port, int32_t slot, int32_t offs, int32_t lock);
// scePadInfoAct(port, slot, actno, term): actno -1: 2 actuators (the small motor, the big one);
// else term 0..3 of that motor (a DualShock 2's: small 0/1/1/1, big 1/1/1/2 as libpad's table)
int32_t pad_info_act(int32_t port, int32_t slot, int32_t actno, int32_t term);
// scePadSetActAlign(port, slot, data[6]): 1
int32_t pad_set_act_align(int32_t port, int32_t slot, uint32_t data);
// scePadInfoPressMode(port, slot): 1 (the pad has pressure-sensitive buttons)
int32_t pad_info_press_mode(int32_t port, int32_t slot);
// scePadEnterPressMode(port, slot): 1
int32_t pad_enter_press_mode(int32_t port, int32_t slot);
// scePadRead(port, slot, data): the pad's last state, 32 bytes to `data` (0 when the port is closed or
// empty): +0 0 (success), +1 0x79 (a DualShock 2 in pressure mode, 9 half-words follow), +2 / +3 the buttons (active low),
// +4..+7 the sticks (right x, y, left x, y), +8..+19 the pressures (right left up down triangle circle cross square
// l1 r1 l2 r2: 0xff pressed, 0 not), the rest 0. Returns 32.
int32_t pad_read(int32_t port, int32_t slot, uint32_t data);
// scePadSetActDirect(port, slot, data[6]): the motors' values (byte 0 the small one, on / off; byte 1
// the big one's level) kept for the host (pad_host_motors); 1
int32_t pad_set_act_direct(int32_t port, int32_t slot, uint32_t data);

// --- the host's side ---
// The game's button bits (libpad's, as the game reads them: 1 = pressed)
enum PadButton : uint16_t {
    kPadL2 = 0x0001, kPadR2 = 0x0002, kPadL1 = 0x0004, kPadR1 = 0x0008,
    kPadTriangle = 0x0010, kPadCircle = 0x0020, kPadCross = 0x0040, kPadSquare = 0x0080,
    kPadSelect = 0x0100, kPadL3 = 0x0200, kPadR3 = 0x0400, kPadStart = 0x0800,
    kPadUp = 0x1000, kPadRight = 0x2000, kPadDown = 0x4000, kPadLeft = 0x8000,
};
struct PadState {
    uint16_t buttons = 0;                                // PadButton bits
    uint8_t lx = 0x80, ly = 0x80, rx = 0x80, ry = 0x80;  // the sticks, 0x80 centred
};
// The state of port 0's pad from now on (the host sets it once a frame). Testing: <PREFIX>PAD_SCRIPT="<frame>:<buttons>,..."
// presses buttons from a host frame on instead (names: start select cross circle square triangle up down left right
// l1 l2 r1 r2 l3 r3; lu ld ll lr / ru rd rl rr a stick pushed fully; '+' joined; '-' none), e.g. "600:start,610:-":
// pad_host_frame applies it.
void pad_host_set(const PadState& s);
void pad_host_frame(uint64_t frame);
// What the game reads now
PadState pad_host_seen();
// The motors as the game last set them: the small one on / off, the big one's level
struct PadMotors {
    bool small = false;
    uint8_t big = 0;
};
PadMotors pad_host_motors();
// How many times the game set the motors (scePadSetActDirect) so far: the host stills the pad when the game stops setting them
// (a load, a pause of the host's loop), as rac1's vibration does after 150 ms without a game frame
uint64_t pad_host_motor_sets();
// (online) what the game reads from now on, in place of the host's pad and the script; null: those again
void pad_host_online(const PadState* s);
// (testing: <PREFIX>AUTOPILOT, padlib.cpp) where the hero is (the level's x, y) and the camera's yaw; false: not known now. Unset,
// there is no autopilot.
using PadAutopilotSource = bool (*)(float& x, float& y, float& yaw);
void pad_autopilot_source(PadAutopilotSource s);

}  // namespace RAC_PS2_NS

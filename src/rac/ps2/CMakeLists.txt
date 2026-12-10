# src/rac/ps2: the PS2 runtime (stage A4, docs/DESIGN.md sections 7 and 12.7). Header-only so far: the headers the generated
# level units reach, the same in rac1 (9ac87129), rac3 (56bb808) and Deadlocked (8fb60ae) apart from names:
#   rac/ps2/ee_types.h        the EE's integer names (s8 .. u64)
#   rac/ps2/vu_interpreter.h  the VU's state, GsPrimitive, the COP2 / micro program entry points, VuMicroRun
#   rac/ps2/vu_xgkick.{h,cpp} the XGKICK's GIF parse (the .cpp since A5's first step: rac1's, rac3's without an unused local)
#   rac/ps2/vu_native.h       the ported micro programs' building blocks (namespace <game>::vun)
#   rac/ps2/vu_native_fast.h  their four-lane SSE2 form: rac3's (fin_m for the EE's macro-mode ops) with rac1's ARM path
#   rac/ps2/vu_simd_shim.h    rac1's NEON twins of the SSE2 subset (ARM only; Deadlocked's sse2neon not taken)
#   rac/ps2/ee_thread.{h,cpp} the game's EE code on the platform's coroutine (start, resume, yield, the vsync wait)
#   rac/ps2/ee_timer.{h,cpp}  the EE's timer count
#   rac/ps2/ee_memory.{h,cpp} the EE's RAM, scratchpad, accessors and journal (A5: rac3's and rac1's union; the .cpp two whole
#                             definitions for now), rac/ps2/hot_inline.h its forced-inline switch, rac/ps2/ee_journal.h,
#                             ee_guard.h, ee_read_watch.h (rac3's). The game defines disc_boot_elf_path (and rac1 bridge_guard_init)
#   rac/ps2/ps2_fpu.h         the EE's float rounding (rac3's, with rac1's, rac2's and Deadlocked's additions)
#   rac/ps2/ee_interpreter.{h,cpp} the R5900 interpreter (the oracle; rac3's ee_exec_alu): rac3's or rac1's (RAC_KNOB_EE_INTERP);
#                             rac3's calls the game's hw_read32 / hw_write32 (its ee_hw) until ee_hw moves
#   rac/ps2/vu_interpreter.cpp the VU interpreter: rac3's or rac1's (RAC_KNOB_VU_INTERP, the .cpp's own: unset rac3's)
#   rac/ps2/vu_cop2.h, vu_efu.h rac3's COP2 table and VU1 EFU; rac/ps2/vu_prof.h the VU programs' timing (rac1's and rac3's)
#   rac/ps2/vu0.{h,cpp}       VU0: its state, VIF0's MPG, the micro programs beside the EE (rac3's; rac1's without vif0_send
#                             and run_to_mbit: RAC_KNOB_VU0_INTERLOCK 0, the .cpp's own, unset 1)
#   rac/ps2/iop_ram, sif_rpc, ee_callback the SIF RPCs to the host's IOP servers (rac3's; rac1's form RAC_KNOB_SIF_FULL 0:
#                             no end function called back, no state save / restore; the .cpp's own knob, unset 1)
# (rac3 56bb808's; rac1's and rac2's are the same code, their comments name rac1's addresses; Deadlocked's ee_thread.cpp
# also enters the EE's rounding around a run, ps2_fpu.h's EeRounding: an A5 knob when Deadlocked comes.)
# Their definitions (vu_interpreter.cpp, vu_xgkick.cpp ...) stay in each game until A5. rac2's VU headers differ (its FMAC
# stall model: VuPipe's cycle fields, VUState::data_gen, the resolver): rac2 keeps its own until A5 unifies the interpreter.
# The namespace: the headers open RAC_PS2_NS, the game's RAC_GAME_NAMESPACE, given here as the one definition the engine passes
# to a game's units (rac/ps2/ns.h: the seam, until a real rac::ps2).
if(NOT "${RAC_GAME_NAMESPACE}" MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR "rac-engine: ps2 needs RAC_GAME_NAMESPACE (an identifier); it is '${RAC_GAME_NAMESPACE}'.")
endif()
rac_engine_add_module(ps2 SOURCES ee_thread.cpp ee_timer.cpp vu_xgkick.cpp ee_memory.cpp ee_interpreter.cpp vu_interpreter.cpp vu0.cpp iop_ram.cpp ee_callback.cpp sif_rpc.cpp PRIVATE_DEPS rac::core DEPS rac::platform)
target_compile_definitions(rac_ps2 PUBLIC RAC_PS2_NS=${RAC_GAME_NAMESPACE})
target_compile_definitions(rac_ps2 PUBLIC "RAC_PS2_ENV_PREFIX=\"${RAC_GAME_ENV_PREFIX}\"")  # (ps2_fpu.h's variables)
# ee_memory.h's variants (docs/a5.md): PUBLIC definitions, because the game's units include the header. Unset: rac3's code.
#   RAC_KNOB_EE_SESSION    0 / 1   rac1's custom-level session RAM, the bridge guard's scratchpad switch, ee_journal_unsaved
#   RAC_KNOB_EE_ACCESSORS  0 / 1 / 2  ee_read / ee_write: rac3's; rac1's inline with the null error out of line; forced inline
if(DEFINED RAC_KNOB_EE_SESSION)
    if(NOT "${RAC_KNOB_EE_SESSION}" MATCHES "^[01]$")
        message(FATAL_ERROR "rac-engine: RAC_KNOB_EE_SESSION is 0 or 1; it is '${RAC_KNOB_EE_SESSION}'.")
    endif()
    if(RAC_KNOB_EE_SESSION)
        target_compile_definitions(rac_ps2 PUBLIC RAC_PS2_EE_SESSION=1)
        target_link_libraries(rac_ps2 PRIVATE rac::verify)  # (rac1's ee_memory hands the slow path's accesses to rac::verify's guard)
    endif()
endif()
if(DEFINED RAC_KNOB_EE_ACCESSORS)
    if(NOT "${RAC_KNOB_EE_ACCESSORS}" MATCHES "^[012]$")
        message(FATAL_ERROR "rac-engine: RAC_KNOB_EE_ACCESSORS is 0, 1 or 2; it is '${RAC_KNOB_EE_ACCESSORS}'.")
    endif()
    if(NOT RAC_KNOB_EE_ACCESSORS EQUAL 0)
        target_compile_definitions(rac_ps2 PUBLIC RAC_PS2_EE_ACCESSORS=${RAC_KNOB_EE_ACCESSORS})
    endif()
endif()
# ps2_fpu.h's variants (docs/a5.md), PUBLIC as ee_memory.h's; each 0 / 1, unset: rac3's code
#   RAC_KNOB_FPU_ARM_FZ        the FPCR's FZ on AArch64 (rac1, rac2, Deadlocked)
#   RAC_KNOB_FPU_RAW           the helpers' raw forms switched by the environment (rac1)
#   RAC_KNOB_FPU_NEAREST_ONCE  <PREFIX>FPU_NEAREST read once (Deadlocked)
foreach(knob FPU_ARM_FZ FPU_RAW FPU_NEAREST_ONCE)
    if(DEFINED RAC_KNOB_${knob})
        if(NOT "${RAC_KNOB_${knob}}" MATCHES "^[01]$")
            message(FATAL_ERROR "rac-engine: RAC_KNOB_${knob} is 0 or 1; it is '${RAC_KNOB_${knob}}'.")
        endif()
        if(RAC_KNOB_${knob})
            target_compile_definitions(rac_ps2 PUBLIC RAC_PS2_${knob}=1)
        endif()
    endif()
endforeach()
# ee_interpreter.h's variant (docs/a5.md), PUBLIC (the class's members differ): RAC_KNOB_EE_INTERP 0 / 1, unset rac3's, 1 rac1's
if(DEFINED RAC_KNOB_EE_INTERP)
    if(NOT "${RAC_KNOB_EE_INTERP}" MATCHES "^[01]$")
        message(FATAL_ERROR "rac-engine: RAC_KNOB_EE_INTERP is 0 or 1; it is '${RAC_KNOB_EE_INTERP}'.")
    endif()
    if(RAC_KNOB_EE_INTERP)
        target_compile_definitions(rac_ps2 PUBLIC RAC_PS2_EE_INTERP=1)
    endif()
endif()
if(DEFINED RAC_KNOB_VU_INTERP AND NOT "${RAC_KNOB_VU_INTERP}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_VU_INTERP is 0 or 1; it is '${RAC_KNOB_VU_INTERP}'.")
endif()
if(DEFINED RAC_KNOB_VU0_INTERLOCK AND NOT "${RAC_KNOB_VU0_INTERLOCK}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_VU0_INTERLOCK is 0 or 1; it is '${RAC_KNOB_VU0_INTERLOCK}'.")
endif()
if(DEFINED RAC_KNOB_SIF_FULL AND NOT "${RAC_KNOB_SIF_FULL}" MATCHES "^[01]$")
    message(FATAL_ERROR "rac-engine: RAC_KNOB_SIF_FULL is 0 or 1; it is '${RAC_KNOB_SIF_FULL}'.")
endif()

// rac/ps2/iop_modules.cpp, group iop, rac3's form (acdd3f4; docs/a5.md "Groups")
#include <rac/ps2/iop_modules.h>

#include <rac/ps2/iop_ram.h>
#include <rac/core/env.h>
#include <rac/platform/platform.h>
#include <rac/ps2/snd989_iop.h>
#include <rac/ps2/snd989_stream.h>

#include <rac/ps2/ns.h>  // (the game's disc: its functions declared below)
#include <rac/ps2/ee_memory.h>
#include <rac/ps2/sif_rpc.h>

#include <cstdio>
#include <ctime>
#include <cstring>
#include <cstdlib>

namespace RAC_PS2_NS {

// (the game's: its disc, the game's runtime/kernel/disc.h)
bool disc_read_ee(uint32_t ee_dst, uint32_t lba, uint32_t sectors);
// (the game's: the session's clock while online, unix seconds of the host's local time written as UTC; 0 = none, the
// host's own clock. rac3's src/net/online.cpp sets it, the offline build returns 0: rac3 docs/online-mp.md 9)
int64_t iop_clock_net();


namespace {
bool sif_log() {
    static const bool on = std::getenv(RAC_ENV("SIF_LOG")) != nullptr;
    return on;
}

// a server not modelled yet: the call logged, the receive buffer left as it is
SifRpcServer unmodelled(uint32_t sid) {
    return [sid](uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) {
        if (sif_log()) {
            std::fprintf(stderr, "[iop] server 0x%08x fno 0x%x send 0x%08x (%u) recv 0x%08x (%u):", sid, fno, send, ssize, recv, rsize);
            for (uint32_t k = 0; k < ssize && k < 32; k += 4) std::fprintf(stderr, " %08x", ee_read<uint32_t>((send & 0x1fffffffu) + k));
            std::fprintf(stderr, "\n");
        }
    };
}
void reply32(uint32_t recv, uint32_t rsize, uint32_t v) {
    if (recv != 0 && rsize >= 4) ee_write<uint32_t>(recv & 0x1fffffffu, v);
}

// cdvdfsv's servers (the EE's libcdvd: sceCdInit 0x12b300, sceCdDiskReady 0x12b800, sceCdMmode, sceCdGetDiskType
// 0x12b000, sceCdRead 0x12ba20): the disc is the code disc (runtime/kernel/disc.h), read at once
void cdvd_init(uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) {
    (void)fno; (void)send; (void)ssize;
    // sceCdInit's answer (16 bytes): sceCdInit reads +4 and +8 (>> 8 below 2: an old module, it returns 2) and +0xc
    // (0xff / 0xfe: no check, a debug flag). *Hypothesis*: +4 / +8 the two modules' versions (2.x), +0xc 0; to check on
    // a PCSX2 dump (0x140b00..0x140b10 after the boot)
    if (recv != 0 && rsize >= 16) {
        const uint32_t r = recv & 0x1fffffffu;
        ee_write<uint32_t>(r, 1);
        ee_write<uint32_t>(r + 4, 0x0200);
        ee_write<uint32_t>(r + 8, 0x0200);
        ee_write<uint32_t>(r + 0xc, 0);
    }
}
void cdvd_ready(uint32_t, uint32_t, uint32_t, uint32_t recv, uint32_t rsize) { reply32(recv, rsize, 2); }  // SCECdComplete: ready
void cdvd_scmd(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0x22:  // sceCdMmode(media): set
        reply32(recv, rsize, 1);
        break;
    case 0x04:  // sceCdGetError: 0, no error (the game polls it while its reads go through the sound driver)
        reply32(recv, rsize, 0);
        break;
    case 0x01: {  // sceCdReadClock: {result, sceCdCLOCK {stat, second, minute, hour, pad, day, month, year}}, the fields in BCD:
        // the host's local time (RAC3_CLOCK=<unix seconds>, testing: that time, fixed, so that two runs read the same clock: level
        // 16's state depends on it, docs/renderer-port.md M11)
        reply32(recv, rsize, 1);
        if (recv != 0 && rsize >= 12) {
            static const char* fixed = std::getenv(RAC_ENV("CLOCK"));
            const int64_t net = iop_clock_net();  // (online: every machine the same time)
            const std::time_t now = net != 0 ? static_cast<std::time_t>(net)
                                    : fixed != nullptr ? static_cast<std::time_t>(std::strtoll(fixed, nullptr, 10)) : std::time(nullptr);
            std::tm t{};
            if (net != 0) ::rac::platform::utc_time(now, &t);  // (online: the host's wall time in every time zone)
            else ::rac::platform::local_time(now, &t);
            auto bcd = [](int v) { return static_cast<uint8_t>(((v / 10) % 10) << 4 | (v % 10)); };
            const uint8_t c[8] = {0, bcd(t.tm_sec), bcd(t.tm_min), bcd(t.tm_hour), 0, bcd(t.tm_mday), bcd(t.tm_mon + 1), bcd(t.tm_year % 100)};
            for (int k = 0; k < 8; ++k) ee_write<uint8_t>((recv & 0x1fffffffu) + 4 + static_cast<uint32_t>(k), c[k]);
        }
        break;
    }
    default:
        std::fprintf(stderr, "[iop] cdvd S-command 0x%x not modelled (send 0x%08x)\n", fno, send);
        reply32(recv, rsize, 0);
        break;
    }
}
void cdvd_ncmd(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0x01: {  // sceCdRead {lsn, sectors, EE buffer, mode (trycount, spindlctrl, datapattern), ...}: 2048-byte sectors
        const uint32_t sp = send & 0x1fffffffu;
        const uint32_t lsn = ee_read<uint32_t>(sp), n = ee_read<uint32_t>(sp + 4), buf = ee_read<uint32_t>(sp + 8) & 0x1fffffffu;
        const uint32_t pattern = ee_read<uint8_t>(sp + 0xe);
        if (pattern != 0) std::fprintf(stderr, "[iop] sceCdRead with data pattern %u not modelled\n", pattern);
        if (!disc_read_ee(buf, lsn, n)) std::fprintf(stderr, "[iop] sceCdRead: sectors 0x%x + %u past the disc\n", lsn, n);
        ee_write<uint32_t>(ee_read<uint32_t>(sp + 0x14) & 0x1fffffffu, 0);  // the read's result word (0x140ac0): no error
        break;
    }
    case 0x0e:  // sceCdGetDiskType: a PS2 DVD
        reply32(recv, rsize, 0x14);
        break;
    default:
        std::fprintf(stderr, "[iop] cdvd N-command 0x%x not modelled (send 0x%08x)\n", fno, send);
        reply32(recv, rsize, 0);
        break;
    }
}
// The sound driver (989snd): its command server 0x123456 and its loader 0x123457, on OpenGOAL's 989snd
// (runtime/iop/snd989_iop.h).
}  // namespace

// What the oracle puts back before each run of a case: the sound driver's game reads in flight (the 989snd players'
// own state, the voices and the banks, is not in it: a case that plays a sound would leave it played)
struct IopState {
    Snd989ReadState reads;
};

namespace {
// The game's IOP_stash_daemon (server 0x11, the IOP module at 0x1059fc0 of the module package the boot sends): a buffer
// in IOP RAM the EE parks data in. Its start allocates 0x89800 bytes when its option bit 0x20000000 is set (its code
// +0x12c); function 2 answers {buffer, 0x64000, buffer + 0x64000 (+0x790), 0} (+0x470). *Hypothesis*: the option set
// (the module is of no use without its buffer, as rac1-native-game's had it); the buffer's IOP address is the host's
// choice (the console's allocator decided it). To check on a PCSX2 dump (0x1d4b00 / 0x1d4b04 / 0x1d4b38 after the boot).
constexpr uint32_t kStashBuffer = 0x00100000u;
void stash_server(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    const uint32_t r = recv & 0x1fffffffu;
    if (fno == 1) {  // the data parked in IOP RAM (by the EE's SIF DMA, sceSifSetDma) back: rsize bytes from the IOP address
        // in the send buffer's first word, to the EE's receive buffer (the level's files, 0x4ad678)
        const uint32_t from = ee_read<uint32_t>(send & 0x1fffffffu) & (kIopRamSize - 1);
        for (uint32_t i = 0; i < rsize; ++i) ee_write<uint8_t>(r + i, iop_ram()[(from + i) & (kIopRamSize - 1)]);
        return;
    }
    if (fno == 2) {
        const uint32_t w[4] = {kStashBuffer, 0x64000, kStashBuffer + 0x64000, 0};
        for (uint32_t i = 0; i < rsize && i < 16; i += 4) ee_write<uint32_t>(r + i, w[i / 4]);
        return;
    }
    std::fprintf(stderr, "[iop] the stash's function %u not modelled\n", fno);
}

// (Deadlocked's, iop_modules_set_loader) The IOP kernel's heap server (0x80000003: the EE's sceSifAllocIopHeap 0x12c240, sceSifFreeIopHeap 0x12c3a8,
// sceSifQueryMaxFreeMemSize 0x12c3c8): the game's module loader 0x460700 asks for the free size, takes a buffer for each
// module's image (filled by SIF DMA), loads it and frees it. A bump allocator below the stash's buffer (kHeapStart..
// kStashBuffer); a free of the last block takes it back. *Hypothesis*: the addresses are the host's choice (the modules
// run on the host, not from IOP RAM).
constexpr uint32_t kHeapStart = 0x00020000u;
uint32_t g_heap_top = kHeapStart, g_heap_last = 0;
void heap_server(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    const uint32_t arg = send != 0 ? ee_read<uint32_t>(send & 0x1fffffffu) : 0;
    switch (fno) {
    case 1: {  // alloc(size): the block, or 0
        const uint32_t size = (arg + 0xffu) & ~0xffu;
        uint32_t a = 0;
        if (size <= kStashBuffer - g_heap_top) {
            a = g_heap_top;
            g_heap_last = a;
            g_heap_top += size;
        }
        reply32(recv, rsize, a);
        break;
    }
    case 2:  // free(block)
        if (arg == g_heap_last && arg != 0) g_heap_top = g_heap_last, g_heap_last = 0;
        reply32(recv, rsize, 0);
        break;
    case 6:  // the largest free block
    case 7:  // the free total (the loader measures each module's own use by it, before and after the load)
        reply32(recv, rsize, kStashBuffer - g_heap_top);
        break;
    default:
        std::fprintf(stderr, "[iop] the heap's function %u not modelled\n", fno);
        reply32(recv, rsize, 0);
        break;
    }
}
// (Deadlocked's, iop_modules_set_loader) The IOP's loadfile server (0x80000006): function 0xff its version; function 6, LoadModuleBuffer (the EE's 0x12c680: {IOP address, args size,
// args}), answers {module id, the module's start result} in the same buffer. The game's modules are host servers
// (started by iop_modules_start), so the load does nothing: each gets a new id and a start result of 0 (RESIDENT_END).
uint32_t g_next_module = 0x20;
void loadfile_server(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    if (fno == 0xff) {  // the module's version, 4 characters (the EE's bind 0x12c4b8; 0x12c5b8 checks it against "3000")
        reply32(recv, rsize, 0x30303033u);
        return;
    }
    if (fno != 6) {
        std::fprintf(stderr, "[iop] loadfile's function %u not modelled (send 0x%08x)\n", fno, send);
        reply32(recv, rsize, 0xfffffffeu);
        return;
    }
    if (recv != 0 && rsize >= 8) {
        ee_write<uint32_t>(recv & 0x1fffffffu, g_next_module++);
        ee_write<uint32_t>((recv & 0x1fffffffu) + 4, 0);
    }
}
bool g_loader = false;  // (iop_modules_set_loader)
}  // namespace

void iop_modules_set_loader(bool on) { g_loader = on; }

void iop_advance() {
    // the driver's reads in flight, done: the data and the status block (snd989_stream.cpp)
    snd989_game_read_finish();
}

bool iop_busy() { return snd989_game_read_pending(); }

// the driver's 1/60 s: its voices and streams played on, the sound of that 1/60 s made (snd989_iop.h)
void iop_vsync() { snd989_iop_vsync(); }

std::shared_ptr<IopState> iop_state_save() {
    auto s = std::make_shared<IopState>();
    s->reads = snd989_read_state_save();
    return s;
}

void iop_state_restore(const std::shared_ptr<IopState>& s) { snd989_read_state_restore(s ? s->reads : Snd989ReadState{}); }

void iop_modules_start() {
    for (uint32_t sid : {0x80000001u, 0x80000003u, 0x80000006u, 0x80000100u, 0x80000101u, 0x80000400u, 0x80000592u, 0x80000593u,
                         0x80000595u, 0x8000059au, 0x8000059cu, 0x80000900u, 0x00123456u, 0x00123457u, 0x00000011u})
        sif_rpc_register(sid, unmodelled(sid));
    auto logged = [](uint32_t sid, SifRpcServer f) {
        return [sid, f](uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) {
            unmodelled(sid)(fno, send, ssize, recv, rsize);  // (the log)
            f(fno, send, ssize, recv, rsize);
        };
    };
    sif_rpc_register(0x80000592u, logged(0x80000592u, cdvd_init));
    sif_rpc_register(0x80000593u, logged(0x80000593u, cdvd_scmd));
    sif_rpc_register(0x80000595u, logged(0x80000595u, cdvd_ncmd));
    sif_rpc_register(0x8000059cu, logged(0x8000059cu, cdvd_ready));
    sif_rpc_register(0x00000011u, logged(0x00000011u, stash_server));
    if (g_loader) {
        g_heap_top = kHeapStart, g_heap_last = 0;
        sif_rpc_register(0x80000003u, logged(0x80000003u, heap_server));
        sif_rpc_register(0x80000006u, logged(0x80000006u, loadfile_server));
    }
    snd989_iop_start();  // (a fresh driver: no banks, no voices, no streams)
    sif_rpc_register(0x00123456u, logged(0x00123456u, snd989_cmd_server));
    sif_rpc_register(0x00123457u, logged(0x00123457u, snd989_loader_server));
}

}  // namespace RAC_PS2_NS

// rac/ps2/sif_rpc.cpp (stage A5, docs/a5.md): rac3's (56bb808); RAC_KNOB_SIF_FULL 0 rac1's (9ac87129): no end function
// called back, no state save / restore, no <PREFIX>SIF_LOG; 2 rac2's: an IOP server the host has none of is bound all the same and answers
// zeros (the game's libraries retry a bind until it is served, forever), and the end function is the caller's to run (it is EE code the game
// has as generated). The `orig:` addresses are rac3's.
#include <rac/ps2/sif_rpc.h>

#include <rac/ps2/iop_ram.h>
#include <rac/core/env.h>
#if !defined(RAC_KNOB_SIF_FULL)
#define RAC_KNOB_SIF_FULL 1
#endif
#if RAC_KNOB_SIF_FULL == 1
#include <rac/ps2/ee_callback.h>
#endif
#include <rac/ps2/ee_memory.h>

#include <cstdio>
#if RAC_KNOB_SIF_FULL
#include <cstdlib>
#endif
#include <map>
#if RAC_KNOB_SIF_FULL == 2
#include <set>
#include <utility>
#endif

namespace RAC_PS2_NS {

namespace {
std::map<uint32_t, SifRpcServer>& servers() {
    static std::map<uint32_t, SifRpcServer> s;
    return s;
}
std::map<uint32_t, uint32_t>& clients() {  // client address -> server id
    static std::map<uint32_t, uint32_t> c;
    return c;
}
}  // namespace

void sif_rpc_register(uint32_t sid, SifRpcServer server) { servers()[sid] = std::move(server); }

#if RAC_KNOB_SIF_FULL
std::map<uint32_t, uint32_t> sif_rpc_state_save() { return clients(); }

void sif_rpc_state_restore(const std::map<uint32_t, uint32_t>& s) { clients() = s; }

#endif
void sif_rpc_reset() { clients().clear(); }

// orig: 0x0011ab20 (libkernel sceSifInitRpc; nothing to set up on the host)
void sif_init_rpc(uint32_t mode) { (void)mode; }

// orig: 0x0011aff8 (libkernel sceSifBindRpc; the IOP answers at once)
int32_t sif_bind_rpc(uint32_t client, uint32_t sid, uint32_t mode) {
    (void)mode;
    ee_write<uint32_t>(client + 0x10, 0);
    ee_write<uint32_t>(client + 0x24, 0);
    ee_write<uint32_t>(client + 0x00, 0);
    if (servers().count(sid) == 0) {
#if RAC_KNOB_SIF_FULL == 2
        std::fprintf(stderr, "[sif] no host IOP server 0x%x: its calls answer zeros\n", sid);
#else
        std::fprintf(stderr, "[sif] no host IOP server 0x%x\n", sid);
        return 0;  // bound to nothing: the caller retries until serve is set
#endif
    }
    clients()[client] = sid;
#if RAC_KNOB_SIF_FULL
    if (std::getenv(RAC_ENV("SIF_LOG")) != nullptr) std::fprintf(stderr, "[sif] client 0x%08x bound to 0x%08x\n", client, sid);
#endif
    ee_write<uint32_t>(client + 0x24, sid);  // serve: non-zero once bound (the IOP's server data)
    return 0;
}

// orig: 0x0011b1c8 (libkernel sceSifCallRpc; the host server runs synchronously)
int32_t sif_call_rpc(uint32_t client, uint32_t fno, uint32_t mode, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize, uint32_t end,
                     uint32_t end_param) {
    (void)mode;
    ee_write<uint32_t>(client + 0x1c, end);
    ee_write<uint32_t>(client + 0x20, end_param);
    ee_write<uint32_t>(client + 0x00, 0);  // no packet in flight
    const auto c = clients().find(client);
    if (c == clients().end()) return -1;
    const auto s = servers().find(c->second);
#if RAC_KNOB_SIF_FULL == 2
    if (s == servers().end()) {
        static std::set<std::pair<uint32_t, uint32_t>> said;
        if (said.insert({c->second, fno}).second)
            std::fprintf(stderr, "[sif] call 0x%x of server 0x%x (none on the host): zeros\n", fno, c->second);
        for (uint32_t i = 0; i < rsize; ++i) ee_write<uint8_t>(recv + i, 0);
        return 0;
    }
#else
    if (s == servers().end()) return -1;
#endif
    s->second(fno, send, ssize, recv, rsize);
#if RAC_KNOB_SIF_FULL == 1
    if (end != 0) ee_call_back(end, end_param);  // the answer is there at once: the EE runs the end function now
#elif RAC_KNOB_SIF_FULL == 0
    if (end != 0) std::fprintf(stderr, "[sif] end function 0x%08x not run (host)\n", end);
#endif
    return 0;
}

// orig: 0x0011b3b8 (libkernel sceSifCheckStatRpc)
int32_t sif_check_stat_rpc(uint32_t client) {
    (void)client;
    return 0;
}

// orig: 0x00118b20 (libkernel sceSifSetDma; the host copies at once)
uint32_t sif_set_dma(uint32_t list, int32_t count) {
    static uint32_t id = 0;
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t t = list + static_cast<uint32_t>(i) * 16;
        const uint32_t src = ee_read<uint32_t>(t), dst = ee_read<uint32_t>(t + 4), n = ee_read<uint32_t>(t + 8);
        for (uint32_t k = 0; k < n; ++k)
            if (dst + k < kIopRamSize) iop_ram()[dst + k] = ee_read<uint8_t>(src + k);
    }
    return ++id;
}

}  // namespace RAC_PS2_NS

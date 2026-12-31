// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/thread.h>
#include <kern/cpu_data.h>
#include <kern/task.h>
#include <pexpert/pexpert.h>
#include <sys/kern_control.h>
#include <sys/kern_control_private.h>
#include <sys/kpi_mbuf.h>
#include <sys/errno.h>
#include <stdarg.h>
#include "nw_abi.h"
#include "XuanyuanWifiAwdl.h"
#include "nw_control_endpoint.h"
#include "WifiFirmware.h"
#include "CaihongOdm.h"

extern "C" bool cai_wlan_isolated();
extern "C" uint8_t *cai_wlan_arena();
extern "C" void native_wifi_logf(int, const char *, ...);
extern "C" bool sheng_wifi_net_start(const uint8_t *);
extern "C" void sheng_wifi_wake(void);
extern "C" void nwk_nw_wifi_rx_state(char *, int);
extern "C" void nwk_nw_wifi_ring_state(char *, int);
extern "C" void opd2404_wifi_notify_link_lost(int);
extern "C" unsigned cai_link_epoch(void);
extern "C" bool cai_drop_stalled(unsigned);
#include "CaihongLease.h"
extern "C" bool opd2404_wifi_retrain_pci(void) __attribute__((weak_import));
extern "C" bool opd2404_gop_asleep(void);

extern "C" int armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *) __attribute__((weak_import));
extern "C" int armcpu_spi_mask(uint32_t, bool) __attribute__((weak_import));

// Unified structured observability macros for Stages 1-4.
// One-click disable after live hardware signoff:
//   1. Compile-time: set `#define UNIXNU_FIX_DEBUG_LOG 0` below to strip all
//      normal state-transition logs while keeping FALLBACK / error logs.
//   2. Boot-time: append `unixnu-fix-log=0` to `unixnu.toml` `args` to silence
//      normal `[UniXNU-FIX]` transition logs without recompiling.
#ifndef UNIXNU_FIX_DEBUG_LOG
#define UNIXNU_FIX_DEBUG_LOG 1
#endif

__attribute__((unused)) static inline bool unixnu_fix_log_enabled(void) {
#if UNIXNU_FIX_DEBUG_LOG
    static int sCached = -1;
    int cur = __atomic_load_n(&sCached, __ATOMIC_RELAXED);
    if (cur < 0) {
        unsigned flag = 1u;
        PE_parse_boot_argn("unixnu-fix-log", &flag, sizeof(flag));
        cur = (flag != 0u) ? 1 : 0;
        __atomic_store_n(&sCached, cur, __ATOMIC_RELAXED);
    }
    return cur != 0;
#else
    return false;
#endif
}

#define UNIXNU_FIX_LOG(stage_str, mod_str, fmt, ...) \
    do { \
        if (unixnu_fix_log_enabled()) { \
            IOLog("[UniXNU-FIX][" stage_str "][" mod_str "] " fmt "\n", ##__VA_ARGS__); \
        } \
    } while (0)

#define UNIXNU_FIX_FALLBACK(stage_str, mod_str, site_str, fmt, ...) \
    do { \
        IOLog("[UniXNU-FIX][" stage_str "][" mod_str "] FALLBACK " site_str " " fmt "\n", ##__VA_ARGS__); \
    } while (0)

extern "C" {
void *nw_cfg80211_primary_bridged(void) __asm__("_nwk_nw_cfg80211_primary");
void lx_rtnl_lock_bridged(void) __asm__("_nwk_lx_rtnl_lock");
void lx_rtnl_unlock_bridged(void) __asm__("_nwk_lx_rtnl_unlock");
void lx_mutex_lock_bridged(void *) __asm__("_nwk_lx_mutex_lock");
void lx_mutex_unlock_bridged(void *) __asm__("_nwk_lx_mutex_unlock");
int ieee80211_set_power_mgmt_bridged(void *wiphy, void *dev, bool enabled, int timeout) __asm__("_nwk_ieee80211_set_power_mgmt");
}
static volatile int gWifiPsActive = 0;
static volatile int gWifiPsWanted = -1;
static bool gWifiPsFallbackCam = false;

static int applyStationPowerSaveOnWorker(bool enable) {
    unsigned psAllowed = 1u;
    PE_parse_boot_argn("opd2404-wifi-ps", &psAllowed, sizeof(psAllowed));
    if (!psAllowed) gWifiPsFallbackCam = true;
    if (gWifiPsFallbackCam) enable = false;
    void *dev = nw_cfg80211_primary_bridged();
    if (!dev) return -19;
    void *wdev = *reinterpret_cast<void **>(static_cast<uint8_t *>(dev) + 0x1a8);
    if (!wdev) return -19;
    void *wiphy = *reinterpret_cast<void **>(wdev);
    if (!wiphy) return -19;
    lx_rtnl_lock_bridged();
    lx_mutex_lock_bridged(wiphy);
    const int rc = ieee80211_set_power_mgmt_bridged(wiphy, dev, enable, 100);
    lx_mutex_unlock_bridged(wiphy);
    lx_rtnl_unlock_bridged();
    if (rc == 0) {
        __atomic_store_n(&gWifiPsActive, enable ? 1 : 0, __ATOMIC_RELEASE);
        UNIXNU_FIX_LOG("Stage-1", "Power", "Wi-Fi 802.11 BMPS power_save=%u timeout_ms=100 rc=0", unsigned(enable));
    } else if (enable) {
        gWifiPsFallbackCam = true;
        __atomic_store_n(&gWifiPsActive, 0, __ATOMIC_RELEASE);
        UNIXNU_FIX_FALLBACK("Stage-1", "Power", "PadWifiRuntime:applyStationPowerSaveOnWorker",
            "BMPS rejected rc=%d, keeping CAM active", rc);
    }
    return rc;
}
extern "C" int opd2404_wifi_get_powersave(void) {
    return __atomic_load_n(&gWifiPsActive, __ATOMIC_ACQUIRE);
}
extern "C" void opd2404_wifi_request_powersave(int enable) {
    __atomic_store_n(&gWifiPsWanted, enable ? 1 : 0, __ATOMIC_RELEASE);
}
namespace {
constexpr uint32_t kPcie0DbiBase = 0x60000000u;
constexpr uint32_t kMsiAddrLo = 0x820u;
constexpr uint32_t kMsiAddrHi = 0x824u;
constexpr uint32_t kMsiEnable0 = 0x828u;
constexpr uint32_t kMsiMask0 = 0x82cu;
constexpr uint32_t kMsiStatus0 = 0x830u;
constexpr uint32_t kMsiSpi = 141u;

volatile uint32_t *gMsiDbi;
volatile uint32_t gMsiCount, gMsiBits;
bool gMsiLineAttached, gMsiStorm;
int gMsiAttachRc = -1;
uint32_t gMsiGood, gMsiArmedAt, gMsiLast, gMsiRecoveries;
uint64_t gMsiSeenMs;
volatile uint32_t *gCfg;
volatile uint32_t *bootRegs;
unsigned bhiOffset;
unsigned runtimeStage, logGeneration, dpSnapGen;
unsigned wakePending, wakeSignals, idlePolls, activePolls;
unsigned linkedShortTimeouts, linkedLongTimeouts;
unsigned dhcpAttempts, dhcpRequests, dhcpRenewRequests, dhcpAcks, dhcpNaks;
uint64_t dhcpLastRenewMs, dhcpLastAckMs, inputAccounted;

static bool caiWifiReport(uint64_t &next, uint64_t now) {
    uint64_t old = __atomic_load_n(&next, __ATOMIC_RELAXED);
    return now >= old && __atomic_compare_exchange_n(&next, &old, now + 2000u,
        false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

// Link events and incoming DHCP run on the wireless worker. An explicit
// disconnect can also arrive from an ioctl. A zero deadline closes the
// window. Sampling the link never rearms it, even if the ACK came first.
uint64_t gDhcpUntil;
unsigned gLinkAttempts;
static bool caiDhcpWaiting() {
    return __atomic_load_n(&gDhcpUntil, __ATOMIC_ACQUIRE) != 0;
}
static void caiDhcpLink(bool up, uint64_t now) {
    __atomic_store_n(&gDhcpUntil, up ? now + 15000u : 0u, __ATOMIC_RELEASE);
}
static bool caiDhcpClose(uint64_t now, bool ack) {
    uint64_t until = __atomic_load_n(&gDhcpUntil, __ATOMIC_ACQUIRE);
    return until && (ack || now >= until) && __atomic_compare_exchange_n(
        &gDhcpUntil, &until, uint64_t(0), false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}
static bool caiWantPs(bool up, int request, bool asleep, bool awdl, bool waiting) {
    return up && !waiting && !awdl && (request < 0 ? asleep : request != 0);
}
static unsigned caiRadioWait(bool msi, bool asleep, bool idle, bool linked, bool waiting, bool awdl) {
    if (waiting || (!idle && !linked)) return 1u; // scan/auth/assoc/keys
    if (!msi) return idle ? 4u : 1u;
    if (awdl) return 32u;
    if (asleep) return 2500u;
    return idle ? 250u : 32u;
}

unsigned inputHanded, inputStalls;
unsigned apiRequests[2], apiScans, apiAccepted, apiRejected;
unsigned countryGetsOk, countryGetsFailed, countryGetLength;
int apiJoinError;
int runtimeResult;
char startupMessage[144];
char dpRxState[240], dpTxReasons[160], dpRingState[200], dpLinkState[128];
char dpFailDump[640], dpStallDump[640];
unsigned stallRecoveries, bootRetries;
constexpr unsigned kBootMsgCap = 64;
struct BootMessage { unsigned seq; char line[128]; };
BootMessage bootMessages[kBootMsgCap]{};
unsigned bootCount, nextMessage = 1;
constexpr unsigned kArenaBlocks = 16384;
struct Arena {uint8_t *va; uint64_t iova; size_t bytes; struct Block {uint32_t off, size; bool used;} *blocks; unsigned count; size_t used, peak; unsigned failures;} gArena;
bool arenaInit() {
    auto *arena=cai_wlan_arena(); if(!arena)return false;
    if (!gArena.blocks) gArena.blocks = static_cast<Arena::Block *>(IOMallocData(kArenaBlocks * sizeof(Arena::Block)));
    if (!gArena.blocks) return false;
    gArena.va = arena; gArena.iova = 0x99000000; gArena.bytes = 96u<<20;
    gArena.blocks[0] = {4096, (uint32_t)(gArena.bytes - 4096), false}; gArena.count = 1;   // the first page is the interrupt sink
    gArena.used = gArena.peak = 4096; gArena.failures = 0;
    bzero(gArena.va, gArena.bytes);
    return true;
}
// Buffers the endpoint reads or writes sit at addresses aligned to their size rounded up to a power of two, with no upper limit: the boot loader
// refuses an image address that is only page aligned, before it makes any transfer (the registers that name the address and size of a failed transfer
// stay zero), the firmware's host memory regions (several MiB) go through the same address translation, and an IOMMU-backed DMA allocator hands out
// addresses aligned that way.
void pLog(int level, const char *line);
void *arenaAlloc(size_t n, uint64_t *bus) {
    if (!n || n > gArena.bytes) return nullptr;
    n = (n + 63) & ~(size_t)63;
    if (n >= 4096) n = (n + 4095) & ~(size_t)4095;
    uint32_t align = 64;
    if (n >= 4096) {align = 4096; while (align < n) align <<= 1;}
    for (unsigned i = 0; i < gArena.count; ++i) {
        Arena::Block &b = gArena.blocks[i];
        if (b.used) continue;
        const uint32_t start = (b.off + align - 1) & ~(align - 1), pad = start - b.off;
        if (b.size < pad + n) continue;
        const bool tail = b.size > pad + n;
        if (gArena.count + (pad ? 1 : 0) + (tail ? 1 : 0) > kArenaBlocks) continue;
        const unsigned extra = (pad ? 1u : 0u) + (tail ? 1u : 0u);
        const Arena::Block whole = b;
        memmove(&gArena.blocks[i + extra], &gArena.blocks[i], (gArena.count - i) * sizeof(Arena::Block));
        gArena.count += extra;
        unsigned at = i;
        if (pad) {gArena.blocks[at] = {whole.off, pad, false}; ++at;}
        gArena.blocks[at] = {start, (uint32_t)n, true};
        if (tail) gArena.blocks[at + 1] = {start + (uint32_t)n, whole.size - pad - (uint32_t)n, false};
        uint8_t *p = gArena.va + start;
        gArena.used += n; if (gArena.used > gArena.peak) gArena.peak = gArena.used;
        bzero(p, n);
        if (bus) *bus = gArena.iova + start;
        return p;
    }
    ++gArena.failures;
    uint32_t freeTotal = 0, freeMax = 0;
    for (unsigned i = 0; i < gArena.count; ++i) if (!gArena.blocks[i].used) {freeTotal += gArena.blocks[i].size; if (gArena.blocks[i].size > freeMax) freeMax = gArena.blocks[i].size;}
    char line[96];
    snprintf(line, sizeof line, "dma window full: want %zu free %u largest %u blocks %u", n, freeTotal, freeMax, gArena.count);
    pLog(3, line);
    // used blocks by size class: up to 4 KiB, 64 KiB, 512 KiB, larger (count and KiB)
    uint32_t cnt[4] = {0, 0, 0, 0}, kib[4] = {0, 0, 0, 0}, big[4] = {0, 0, 0, 0};
    for (unsigned i = 0; i < gArena.count; ++i) if (gArena.blocks[i].used) {
        const uint32_t sz = gArena.blocks[i].size;
        const unsigned c = sz <= 4096 ? 0 : sz <= 65536 ? 1 : sz <= 524288 ? 2 : 3;
        ++cnt[c]; kib[c] += sz / 1024;
        for (unsigned k = 0; k < 4; ++k) if (sz > big[k]) {for (unsigned m = 3; m > k; --m) big[m] = big[m - 1]; big[k] = sz; break;}
    }
    snprintf(line, sizeof line, "dma used: <=4K %u/%uK <=64K %u/%uK <=512K %u/%uK more %u/%uK", cnt[0], kib[0], cnt[1], kib[1], cnt[2], kib[2], cnt[3], kib[3]);
    pLog(3, line);
    snprintf(line, sizeof line, "dma largest used: %u %u %u %u", big[0], big[1], big[2], big[3]);
    pLog(3, line);
    return nullptr;
}
void arenaFree(void *p) {
    if (!p || (uint8_t *)p < gArena.va || (uint8_t *)p >= gArena.va + gArena.bytes) return;
    const uint32_t off = (uint32_t)((uint8_t *)p - gArena.va);
    for (unsigned i = 0; i < gArena.count; ++i) {
        if (gArena.blocks[i].off != off || !gArena.blocks[i].used) continue;
        gArena.used -= gArena.blocks[i].size;
        gArena.blocks[i].used = false;
        if (i + 1 < gArena.count && !gArena.blocks[i + 1].used) {gArena.blocks[i].size += gArena.blocks[i + 1].size; memmove(&gArena.blocks[i + 1], &gArena.blocks[i + 2], (gArena.count - i - 2) * sizeof(Arena::Block)); --gArena.count;}
        if (i > 0 && !gArena.blocks[i - 1].used) {gArena.blocks[i - 1].size += gArena.blocks[i].size; memmove(&gArena.blocks[i], &gArena.blocks[i + 1], (gArena.count - i - 1) * sizeof(Arena::Block)); --gArena.count;}
        return;
    }
}

uint64_t pNowNs() {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time(), &ns); return ns;}
uint64_t pBootNs() {uint64_t ns = 0; absolutetime_to_nanoseconds(mach_continuous_time(), &ns); return ns;}
void pBusyDelayUs(unsigned int us) { IODelay(us); }
uint64_t pNow() {return pNowNs() / 1000000;}
void pSleep(unsigned ms) {IOSleep(ms);}
volatile uint32_t gMsiPending;
bool gMsiAttached;
void pPoll() {
    nw_wifi_irq_mode(gMsiAttached);
    const uint32_t pending = __atomic_exchange_n(&gMsiPending, 0u, __ATOMIC_ACQ_REL);
    if (pending) nw_wifi_irq_pending(pending);
    nw_wifi_poll();
}
void pHalt() {for (;;) IOSleep(1000);}
void *hAlloc(size_t n) {
    uint8_t *p = static_cast<uint8_t *>(IOMallocData(n + 16));
    if (!p) return nullptr;
    *reinterpret_cast<size_t *>(p) = n + 16;
    return p + 16;
}
void hFree(void *q) {
    if (!q) return;
    uint8_t *p = static_cast<uint8_t *>(q) - 16;
    IOFreeData(p, *reinterpret_cast<size_t *>(p));
}
void *pDmaAlloc(size_t n, uint64_t *bus) {return arenaAlloc(n, bus);}
void pDmaFree(size_t, void *p, uint64_t) {arenaFree(p);}
uint64_t pDmaMap(void *p, size_t n, int) {
    if (!p || !n || !gArena.va) return 0;
    const uintptr_t offset=reinterpret_cast<uintptr_t>(p)-reinterpret_cast<uintptr_t>(gArena.va);
    if(offset>=gArena.bytes)return 0;
    return n <= gArena.bytes-offset ? gArena.iova+offset : 0;
}
void pDmaSync(uint64_t, size_t, int) { __asm__ volatile("dsb sy" ::: "memory"); }

bool boardMac(uint8_t m[6]) {
    auto *chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane);
    auto *wifi=chosen ? OSDynamicCast(OSData,chosen->getProperty("mac-address-wifi0")) : nullptr;
    auto *bt=chosen ? OSDynamicCast(OSData,chosen->getProperty("mac-address-bluetooth0")) : nullptr;
    bool ok=wifi && bt && wifi->getLength()==6 && bt->getLength()==6 && !wifi->isEqualTo(bt);
    if(ok) {
        memcpy(m,wifi->getBytesNoCopy(),6);
        const uint8_t empty[6]={};
        ok=!(m[0]&1) && memcmp(m,empty,6)!=0;
    }
    OSSafeReleaseNULL(chosen);
    static unsigned seen;
    if(!(__atomic_fetch_or(&seen,ok?1u:2u,__ATOMIC_RELAXED)&(ok?1u:2u)))
        UNIXNU_FIX_LOG("Stage-R2","Radio","wlan_mac.bin ADT valid=%u",unsigned(ok));
    return ok;
}
int macFile(const uint8_t **data, size_t *size) {
    static char text[40]; static size_t len;
    if (!len) {
        uint8_t m[6];
        if (!boardMac(m)) return -1;
        len = (size_t)snprintf(text, sizeof text, "address=%02x%02x%02x%02x%02x%02x\n", m[0], m[1], m[2], m[3], m[4], m[5]);
    }
    *data = (const uint8_t *)text; *size = len;
    return 0;
}
// The system's own record of the Wi-Fi address, as a boot loader leaves it in the device tree: the wireless daemon derives every network's
// private address from it (MobileGestalt WifiAddressData) and aborts a join without it.
void publishMac() {
    uint8_t m[6];
    if (!boardMac(m)) return;
    if (IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane)) {
        if (!chosen->getProperty("mac-address-wifi0")) chosen->setProperty("mac-address-wifi0", m, sizeof m);
        chosen->release();
    }
    if (IORegistryEntry *wlan = IORegistryEntry::fromPath("/arm-io/wlan", gIODTPlane)) {
        if (!wlan->getProperty("local-mac-address")) wlan->setProperty("local-mac-address", m, sizeof m);
        wlan->release();
    }
}
int pFwGet(const char *path,const uint8_t **data,size_t *size){
    if(!path||!data||!size)return -1;
    const char *base=path;for(auto c=path;*c;++c)if(*c=='/')base=c+1;
    if(!strcmp(base,"wlan_mac.bin"))return macFile(data,size);
    struct Blob {char name[24];uint8_t *buffer;size_t n;};
    static Blob cache[8];
    for(auto &b:cache){
        if(!b.buffer){
            if(strlen(base)>=sizeof b.name)return -1;
            int rc=sheng_wifi_firmware_read(base,&b.buffer,&b.n);
            IOLog("cai-wlan-worker: fw leaf=%s rc=%d bytes=%u\n",base,rc,unsigned(b.n));
            if(rc)return -1;
            strlcpy(b.name,base,sizeof b.name);
        }
        if(!strcmp(base,b.name)){*data=b.buffer;*size=b.n;return 0;}
    }
    return -1;
}
uint32_t gPcieCap, gMsiCap;
int findCaps() {
    uint8_t cap = (uint8_t)(gCfg[0x34 / 4] & 0xff);
    for (unsigned guard = 0; cap >= 0x40 && guard < 48; ++guard) {
        const uint32_t w = gCfg[cap / 4];
        if ((uint8_t)w == 0x10) gPcieCap = cap;
        if ((uint8_t)w == 0x05) gMsiCap = cap;
        cap = (uint8_t)(w >> 8);
    }
    return gPcieCap && gMsiCap;
}
int pCfgRead(int off, int size, uint32_t *v) {
    uint32_t o = (uint32_t)off;
    if (o & 0x80000000u) o = gPcieCap + (o & 0x7fffffffu);
    if ((size != 1 && size != 2 && size != 4) || o > 4096u-size || (o & (size-1))) return -1;
    const uint32_t w = gCfg[(o & ~3u) / 4];
    *v = size == 4 ? w : size == 2 ? (w >> ((o & 2) * 8)) & 0xffff : (w >> ((o & 3) * 8)) & 0xff;
    return 0;
}
int pCfgWrite(int off, int size, uint32_t v) {
    uint32_t o = (uint32_t)off;
    if (o & 0x80000000u) o = gPcieCap + (o & 0x7fffffffu);
    if ((size != 1 && size != 2 && size != 4) || o > 4096u-size || (o & (size-1))) return -1;
    if(o==4 && (v&4) && !(gCfg[1]&4) && !cai_wlan_isolated())return -1;
    if (size == 4) {gCfg[o / 4] = v; return 0;}
    const unsigned shift = (size == 2 ? (o & 2) : (o & 3)) * 8;
    const uint32_t mask = (size == 2 ? 0xffffu : 0xffu) << shift;
    gCfg[(o & ~3u) / 4] = (gCfg[(o & ~3u) / 4] & ~mask) | ((v << shift) & mask);
    return 0;
}
int pMsiTarget(uint32_t *lo, uint32_t *hi, uint32_t *data) {*lo = (uint32_t)gArena.iova; *hi = (uint32_t)(gArena.iova >> 32); *data = 0; return 0;}

struct ControlClient {uint64_t session; uint32_t unit;};
kern_ctl_ref gControlRef;
IOLock *gControlLock;
ControlClient *gControlClient;
errno_t controlError(int status) {
    switch (status) {
        case NW_CONTROL_OK: return 0;
        case NW_CONTROL_INVALID: return EINVAL;
        case NW_CONTROL_BUSY: return EWOULDBLOCK;
        case NW_CONTROL_NOT_READY: return ENXIO;
        case NW_CONTROL_AUTH_FAILED: return EACCES;
        case NW_CONTROL_TIMED_OUT: return ETIMEDOUT;
        case NW_CONTROL_UNSUPPORTED: return EOPNOTSUPP;
        case NW_CONTROL_NO_MEMORY: return ENOBUFS;
        case NW_CONTROL_NOT_FOUND: return ENOENT;
        case NW_CONTROL_STALE: return ESTALE;
        default: return EIO;
    }
}
errno_t controlConnect(kern_ctl_ref, sockaddr_ctl *address, void **information) {
    auto *owner = static_cast<ControlClient *>(IOMalloc(sizeof(ControlClient)));
    if (!owner) return ENOMEM;
    const int status = nw_wifi_control_attach(&owner->session);
    if (status) {IOFree(owner, sizeof(*owner)); return controlError(status);}
    owner->unit = address->sc_unit;
    IOLockLock(gControlLock); gControlClient = owner; IOLockUnlock(gControlLock);
    *information = owner; return 0;
}
errno_t controlDisconnect(kern_ctl_ref, uint32_t, void *information) {
    // XNU invokes disconnect after a failed connect, with no client context.
    if (!information) return 0;
    auto *owner = static_cast<ControlClient *>(information);
    nw_wifi_control_detach(owner->session);
    IOLockLock(gControlLock); if (gControlClient == owner) gControlClient = nullptr; IOLockUnlock(gControlLock);
    IOFree(owner, sizeof(*owner)); return 0;
}
int controlReadMbuf(void *source, void *destination, size_t length) {
    return mbuf_copydata(static_cast<mbuf_t>(source), 0, length, destination);
}
errno_t controlReceive(kern_ctl_ref, uint32_t, void *information, mbuf_t packet, int) {
    auto *owner = static_cast<ControlClient *>(information);
    const int status = nw_wifi_control_receive(owner->session, mbuf_pkthdr_len(packet), controlReadMbuf, packet);
    mbuf_freem(packet); return controlError(status);
}
void controlReceived(kern_ctl_ref, uint32_t, void *information, int) {
    nw_wifi_control_writable(static_cast<ControlClient *>(information)->session);
}
errno_t controlGetOption(kern_ctl_ref, uint32_t, void *information, int option, void *bytes, size_t *length) {
    if (option != NW_CONTROL_GET_SESSION) return ENOPROTOOPT;
    if (!length) return EINVAL;
    if (!bytes || *length < sizeof(uint64_t)) {*length = sizeof(uint64_t); return EMSGSIZE;}
    const uint64_t session = static_cast<ControlClient *>(information)->session;
    memcpy(bytes, &session, sizeof(session)); *length = sizeof(session); return 0;
}
int controlSend(void *, uint64_t session, const void *bytes, size_t length) {
    IOLockLock(gControlLock);
    const bool active = gControlClient && gControlClient->session == session;
    const uint32_t unit = active ? gControlClient->unit : 0;
    IOLockUnlock(gControlLock);
    if (!active) return NW_CONTROL_SEND_CLOSED;
    // No adapter lock is held while the socket layer takes its own locks.
    const errno_t result = ctl_enqueuedata(gControlRef, unit, const_cast<void *>(bytes), length, CTL_DATA_EOR);
    if (!result) return NW_CONTROL_SEND_OK;
    if (result == ENOBUFS || result == EWOULDBLOCK) return NW_CONTROL_SEND_AGAIN;
    return NW_CONTROL_SEND_CLOSED;
}
void controlWake(void *) {sheng_wifi_wake();}
int controlStart() {
    if (gControlRef) return 0;
    if (!gControlLock) gControlLock = IOLockAlloc();
    if (!gControlLock) return ENOMEM;
    kern_ctl_reg registration{};
    snprintf(registration.ctl_name, sizeof(registration.ctl_name), "%s", NW_CONTROL_NAME);
    registration.ctl_flags = CTL_FLAG_PRIVILEGED | CTL_FLAG_REG_EXTENDED;
    registration.ctl_sendsize = 256 * 1024; registration.ctl_recvsize = 512 * 1024;
    registration.ctl_connect = controlConnect; registration.ctl_disconnect = controlDisconnect;
    registration.ctl_send = controlReceive; registration.ctl_getopt = controlGetOption; registration.ctl_rcvd = controlReceived;
    const errno_t result = ctl_register(&registration, &gControlRef);
    if (result) return result;
    const nw_control_transport transport{nullptr, controlSend, controlWake};
    const int status = nw_wifi_control_transport_set(&transport);
    if (status) {ctl_deregister(gControlRef); gControlRef = nullptr; return controlError(status);}
    return 0;
}



void pLog(int level, const char *line) {
    static unsigned radioErrors;
    if(level<=4 && (!strncmp(line,"unable to select scan",21) || !strncmp(line,"failed to start scan",20) ||
       !strncmp(line,"failed to create vdev",21) || !strncmp(line,"failed to start vdev",20) ||
       !strncmp(line,"failed to send scan",19) || !strncmp(line,"failed to set reg",17)) && radioErrors++<6)
        IOLog("cai-wlan-worker: radio %.88s\n",line);
    const bool startup = __atomic_load_n(&runtimeStage, __ATOMIC_RELAXED) < 4 || nw_wifi_stats.stage < 4;
    static unsigned reports;
    if(startup && level<=6 && (!strncmp(line,"qmi ",4) || !strncmp(line,"qrtr:",5) ||
       !strncmp(line,"firmware",8) || !strncmp(line,"failed to ",10) || !strncmp(line,"chip_id",7) ||
       !strncmp(line,"mhi ",4) || !strncmp(line,"stock board",11) || !strncmp(line,"timeout",7)) &&
       __atomic_add_fetch(&reports,1u,__ATOMIC_RELAXED)<=40){
        char part[101];strlcpy(part,line,sizeof part);
        if(char *e=strchr(part,'\n'))*e=0;
        IOLog("cai-wlan-worker: startup %d %s\n",level,part);
    }
    const bool joinProgress = !strncmp(line, "wifi-net: auto join ", sizeof("wifi-net: auto join ") - 1) ||
        !strncmp(line, "wifi-net: no Ethernet controller", sizeof("wifi-net: no Ethernet controller") - 1);
    const bool runtimeEvent = level <= 4 ||
        !strncmp(line, "wifi-net: join", 14) ||
        !strncmp(line, "wifi-net: link", 14) ||
        !strncmp(line, "wifi-net: leave", 15) ||
        !strncmp(line, "wifi-net: power", 15) ||
        !strncmp(line, "wifi-net: dhcp", 14) ||
        !strncmp(line, "wifi-net: switching", 19) ||
        !strncmp(line, "wifi-net: ignore", 16) ||
        !strncmp(line, "wifi-net: disconnect", 20) ||
        !strncmp(line, "wifi-net: explicit", 18) ||
        !strncmp(line, "wifi-net: transmit", 18) ||
        !strncmp(line, "wifi: radio", 11) ||
        !strncmp(line, "wifi: rx", 8) ||
        !strncmp(line, "wifi: fw", 8);
    if (level <= 6 && (startup || joinProgress)) {
        // Record startup diagnostics before the station can be given a network.
        __atomic_add_fetch(&logGeneration, 1u, __ATOMIC_ACQ_REL);
        strlcpy(startupMessage, line, sizeof(startupMessage));
        __atomic_add_fetch(&logGeneration, 1u, __ATOMIC_RELEASE);
    }
    if (runtimeEvent || (startup && (joinProgress || !strncmp(line, "wifi: Data firmware", 19) ||
        !strncmp(line, "chip_id", 7) || !strncmp(line, "qmi ", 4) || !strncmp(line, "firmware", 8)))) {
        const unsigned seq = __atomic_add_fetch(&bootCount, 1u, __ATOMIC_RELAXED);
        auto &record = bootMessages[(seq - 1) % kBootMsgCap];
        __atomic_store_n(&record.seq, 0u, __ATOMIC_RELEASE);
        strlcpy(record.line, line, sizeof(record.line));
        if (char *end = strchr(record.line, '\n')) *end = 0;
        __atomic_store_n(&record.seq, seq, __ATOMIC_RELEASE);
    }
}
void setStage(unsigned stage) { IOLog("cai-wlan-worker: ath12k stage=%u\n",stage); __atomic_store_n(&runtimeStage, stage, __ATOMIC_RELEASE); }

void snapshotDpState() {
    char rx[sizeof(dpRxState)]{};
    char tx[sizeof(dpTxReasons)]{};
    char ring[sizeof(dpRingState)]{};
    char link[sizeof(dpLinkState)]{};
    nwk_nw_wifi_rx_state(rx, sizeof(rx));
    nw_wifi_tx_reasons(tx, sizeof(tx));
    nwk_nw_wifi_ring_state(ring, sizeof(ring));
    nw_wifi_link_state(link, sizeof(link));
    __atomic_add_fetch(&dpSnapGen, 1u, __ATOMIC_ACQ_REL);
    memcpy(dpRxState, rx, sizeof(dpRxState));
    memcpy(dpTxReasons, tx, sizeof(dpTxReasons));
    memcpy(dpRingState, ring, sizeof(dpRingState));
    memcpy(dpLinkState, link, sizeof(dpLinkState));
    __atomic_add_fetch(&dpSnapGen, 1u, __ATOMIC_RELEASE);
}

unsigned waitForRadio(unsigned maxMs) {
    const unsigned ms = nw_wifi_wait_ms(maxMs);
    if (!ms || __atomic_exchange_n(&wakePending, 0u, __ATOMIC_ACQUIRE)) return 0;
    if (assert_wait_timeout(event_t(&wakePending), THREAD_UNINT, ms, NSEC_PER_MSEC) != THREAD_WAITING) return 0;
    if (__atomic_exchange_n(&wakePending, 0u, __ATOMIC_ACQUIRE)) {
        clear_wait(current_thread(), THREAD_AWAKENED);
        return 0;
    }
    return thread_block(THREAD_CONTINUE_NULL) == THREAD_TIMED_OUT ? ms : 0;
}
void msiIrq(void *) {
    if (!gMsiDbi) {
        if (armcpu_spi_mask) armcpu_spi_mask(32u + kMsiSpi, true);
        return;
    }
    const uint32_t status = gMsiDbi[kMsiStatus0 / 4];
    if (status == 0xffffffffu) {
        // Link/DBI read fault: mask SPI 141 permanently and fall back to polling.
        if (armcpu_spi_mask) armcpu_spi_mask(32u + kMsiSpi, true);
        __atomic_store_n(&gMsiStorm,true,__ATOMIC_RELEASE);
        sheng_wifi_wake();
        return;
    }
    if (status) {
        gMsiDbi[kMsiStatus0 / 4] = status;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    __atomic_add_fetch(&gMsiCount, 1u, __ATOMIC_RELEASE);
    __atomic_fetch_or(&gMsiBits, status, __ATOMIC_RELAXED);
    if (status) {
        __atomic_fetch_or(&gMsiPending,status,__ATOMIC_RELEASE);
        __atomic_add_fetch(&gMsiGood,1u,__ATOMIC_RELEASE);
    }
    static uint32_t empty;
    empty = status ? 0u : empty + 1u;
    if (empty > 100000u) {
        gMsiDbi[kMsiEnable0 / 4] = 0u;
        __asm__ volatile("dsb sy" ::: "memory");
        if (armcpu_spi_mask) armcpu_spi_mask(32u + kMsiSpi, true);
        __atomic_store_n(&gMsiStorm,true,__ATOMIC_RELEASE);
    }
    sheng_wifi_wake();
}

void msiProgramAndAttach() {
    uint32_t enableMsi = 1u;
    PE_parse_boot_argn("wifi-msi", &enableMsi, sizeof(enableMsi));
    if (!enableMsi || !gMsiDbi || !armcpu_spi_mask || !cai_wlan_isolated() ||
        !gArena.va || gArena.iova!=0x99000000ULL || gArena.bytes!=(96u<<20) ||
        !gMsiCap || !gCfg || gCfg[0]!=0x110717cbu ||
        gMsiDbi[kMsiStatus0/4]==0xffffffffu || __atomic_load_n(&gMsiStorm,__ATOMIC_ACQUIRE)) return;
    if (!gMsiLineAttached) {
        if (!armcpu_spi_attach) {
            gMsiAttachRc = -78;
            return;
        }
        gMsiAttachRc = armcpu_spi_attach(32u + kMsiSpi, false, msiIrq, nullptr, nullptr, nullptr);
        gMsiLineAttached = (gMsiAttachRc == 0);
    }
    if (!gMsiLineAttached || __atomic_load_n(&gMsiStorm,__ATOMIC_ACQUIRE)) return;
    gMsiDbi[kMsiAddrLo / 4] = static_cast<uint32_t>(gArena.iova);
    gMsiDbi[kMsiAddrHi / 4] = static_cast<uint32_t>(gArena.iova >> 32);
    gMsiDbi[kMsiMask0 / 4] = 0u;
    gMsiDbi[kMsiEnable0 / 4] = 0xffffffffu;
    __asm__ volatile("dsb sy" ::: "memory");
}

void maybeActivateMsiMode() {
    if (!gMsiLineAttached) return;
    const uint32_t good=__atomic_load_n(&gMsiGood,__ATOMIC_ACQUIRE);
    const bool fault=__atomic_load_n(&gMsiStorm,__ATOMIC_ACQUIRE);
    const uint64_t now=pNow();
    if (good!=gMsiLast) {gMsiLast=good;gMsiSeenMs=now;}
    const bool txAwaitingMsi = caiDhcpWaiting() && (now - gMsiSeenMs >= 1500);
    if (gMsiAttached && (fault || txAwaitingMsi)) {
        gMsiAttached=false;
        nw_wifi_irq_mode(0);
        gMsiArmedAt=good;
        ++gMsiRecoveries;
        UNIXNU_FIX_FALLBACK("Stage-1", "Power", "PadWifiRuntime:maybeActivateMsiMode",
            "MSI->poll fallback fault=%u txWait=%u recoveries=%u",
            unsigned(fault), unsigned(txAwaitingMsi), gMsiRecoveries);
    }
    if (fault) return;
    const uint32_t pending=__atomic_exchange_n(&gMsiPending,0u,__ATOMIC_ACQ_REL);
    if (pending) nw_wifi_irq_pending(pending);
    if (!gMsiAttached && good-gMsiArmedAt>=4u) {
        gMsiAttached = true;
        nw_wifi_irq_mode(1);
        native_wifi_logf(6, "wifi: DWC iMSI SPI %u active (count=%u bits=0x%x)",
                         kMsiSpi, __atomic_load_n(&gMsiCount, __ATOMIC_RELAXED),
                         __atomic_load_n(&gMsiBits, __ATOMIC_RELAXED));
    }
}

}

extern "C" int opd2404_wifi_background_scan(void);
extern "C" void opd2404_wifi_link(bool up) {
    if (up) gLinkAttempts = __atomic_load_n(&dhcpAttempts, __ATOMIC_RELAXED);
    const uint64_t now = pNow();
    caiDhcpLink(up, now);
    static uint64_t reportAt[2];
    if (caiWifiReport(reportAt[up], now))
        UNIXNU_FIX_LOG("Stage-R2","DHCP","link=%u pending=%u",unsigned(up),unsigned(caiDhcpWaiting()));
}
extern "C" void opd2404_wifi_dhcp(bool out, unsigned type, bool hasAddress) {
    if (out && (type==1 || type==3)) __atomic_add_fetch(&dhcpAttempts,1u,__ATOMIC_RELAXED);
    if (out && type == 3) {
        __atomic_add_fetch(&dhcpRequests, 1u, __ATOMIC_RELAXED);
        if (hasAddress) {
            __atomic_store_n(&dhcpLastRenewMs, pNow(), __ATOMIC_RELAXED);
            __atomic_add_fetch(&dhcpRenewRequests, 1u, __ATOMIC_RELAXED);
        }
    } else if (!out && (type == 5 || type == 6)) {
        if (type == 5) {
            const uint64_t now = pNow();
            __atomic_store_n(&dhcpLastAckMs, now, __ATOMIC_RELAXED);
            static uint64_t reportAt;
            if (caiDhcpClose(now, true) && caiWifiReport(reportAt, now))
                UNIXNU_FIX_LOG("Stage-R2","DHCP","ack attempts=%u",
                    __atomic_load_n(&dhcpAttempts,__ATOMIC_RELAXED)-gLinkAttempts);
        }
        __atomic_add_fetch(type == 5 ? &dhcpAcks : &dhcpNaks, 1u, __ATOMIC_RELAXED);
    }
}
extern "C" bool opd2404_wifi_dhcp_pending(void) {
    return caiDhcpWaiting();
}
extern "C" void opd2404_wifi_input_progress(unsigned handed, uint64_t accounted, bool beginStall) {
    __atomic_store_n(&inputHanded, handed, __ATOMIC_RELAXED);
    __atomic_store_n(&inputAccounted, accounted, __ATOMIC_RELAXED);
    if (beginStall) __atomic_add_fetch(&inputStalls, 1u, __ATOMIC_RELAXED);
}
extern "C" void native_wifi_logf(int level, const char *fmt, ...) {
    char line[160];
    va_list args; va_start(args, fmt); vsnprintf(line, sizeof(line), fmt, args); va_end(args);
    pLog(level, line);
}
extern "C" void sheng_wifi_wake(void) {
    if (!__atomic_exchange_n(&wakePending, 1u, __ATOMIC_RELEASE)) {
        __atomic_add_fetch(&wakeSignals, 1u, __ATOMIC_RELAXED);
        thread_wakeup(event_t(&wakePending));
    }
}
extern "C" void opd2404_wifi_country_get(unsigned length, int error) {
    __atomic_store_n(&countryGetLength, length, __ATOMIC_RELAXED);
    __atomic_add_fetch(error ? &countryGetsFailed : &countryGetsOk, 1u, __ATOMIC_RELAXED);
}
extern "C" void opd2404_wifi_request_observed(bool userClient, bool scan, bool join, int error) {
    __atomic_add_fetch(&apiRequests[userClient ? 1 : 0], 1u, __ATOMIC_RELAXED);
    if (scan) __atomic_add_fetch(&apiScans, 1u, __ATOMIC_RELAXED);
    if (join) {
        __atomic_store_n(&apiJoinError, error, __ATOMIC_RELAXED);
        __atomic_add_fetch(error ? &apiRejected : &apiAccepted, 1u, __ATOMIC_RELAXED);
    }
}
extern "C" int sheng_wifi_file(const char *name, const uint8_t **data, size_t *size) {
    return pFwGet(name, data, size);
}
extern "C" int opd2404_wifi_is_up(void) {
    if (__atomic_load_n(&runtimeStage, __ATOMIC_ACQUIRE) < 4) return 0;
    nw_wifi_status station{};
    nw_wifi_status_get(&station);
    return station.state == NW_STA_UP ? 1 : 0;
}
static unsigned formatWifiReport(char *text, size_t room, bool consumeLogs, unsigned maxRecentLogs) {
    const unsigned stage = __atomic_load_n(&runtimeStage, __ATOMIC_ACQUIRE);
    if (!stage) return 0;
    char message[sizeof(startupMessage)]{};
    unsigned before = __atomic_load_n(&logGeneration, __ATOMIC_ACQUIRE);
    if (!(before & 1)) memcpy(message, startupMessage, sizeof(message));
    if (before != __atomic_load_n(&logGeneration, __ATOMIC_ACQUIRE)) message[0] = 0;
    char rx[sizeof(dpRxState)]{}, tx[sizeof(dpTxReasons)]{}, ring[sizeof(dpRingState)]{}, link[sizeof(dpLinkState)]{};
    char failDump[sizeof(dpFailDump)]{}, stallDump[sizeof(dpStallDump)]{};
    unsigned dpBefore = __atomic_load_n(&dpSnapGen, __ATOMIC_ACQUIRE);
    if (!(dpBefore & 1)) {
        memcpy(rx, dpRxState, sizeof(rx));
        memcpy(tx, dpTxReasons, sizeof(tx));
        memcpy(ring, dpRingState, sizeof(ring));
        memcpy(link, dpLinkState, sizeof(link));
        memcpy(failDump, dpFailDump, sizeof(failDump));
        memcpy(stallDump, dpStallDump, sizeof(stallDump));
    }
    if (dpBefore != __atomic_load_n(&dpSnapGen, __ATOMIC_ACQUIRE)) { rx[0] = tx[0] = ring[0] = link[0] = failDump[0] = stallDump[0] = 0; }
    nw_wifi_status station{};
    nw_control_stats control{};
    if (stage >= 4) nw_wifi_status_get(&station);
    if (stage >= 4) nw_wifi_control_stats_get(&control);
    uint32_t ee = 0, bhi = 0;
    if (stage >= 3) {

        ee = bootRegs[(bhiOffset + 0x28) / 4];
        bhi = bootRegs[(bhiOffset + 0x2c) / 4];
    }
    const int n = snprintf(text, room,
        "cai-wlan-worker: ath12k stage=%u start=%d driver=%u err=%d scans=%u bss=%u frames=%u station=%u dma_kib=%u fail=%u ee=%x bhi=%x control=%llu:%llu result=%d freq=%u dispatch=%llu:%llu op=%u:%u"
        " ioctl=%u userclient=%u api_scans=%u assoc_ok=%u assoc_err=%u assoc_errno=%d wakes=%u idle_polls=%u active_polls=%u country_ok=%u country_err=%u country_len=%u"
        " linked_short=%u linked_long=%u dhcp_request=%u dhcp_renew_rebind=%u dhcp_ack=%u dhcp_nak=%u"
        " last_renew_ms=%llu last_ack_ms=%llu input_handed=%u input_accounted=%llu input_stalls=%u stall_rec=%u boot_retries=%u\n"
        "OPD2404 ath12k dp: rx=[%s] tx=[%s] ring=[%s] link=[%s]\n"
        "%s%s"
        "OPD2404 ath12k startup: %s\n", stage, runtimeResult, nw_wifi_stats.stage, nw_wifi_stats.last_err,
        nw_wifi_stats.scans, nw_wifi_stats.bss_seen, nw_wifi_stats.frames, station.state,
        unsigned(gArena.peak / 1024), gArena.failures, ee, bhi, 
        (unsigned long long)control.connections, (unsigned long long)control.active_session, station.result, station.freq_mhz,
        (unsigned long long)control.dispatched, (unsigned long long)control.accepted, control.last_operation, control.last_status,
        __atomic_load_n(&apiRequests[0], __ATOMIC_RELAXED), __atomic_load_n(&apiRequests[1], __ATOMIC_RELAXED),
        __atomic_load_n(&apiScans, __ATOMIC_RELAXED), __atomic_load_n(&apiAccepted, __ATOMIC_RELAXED),
        __atomic_load_n(&apiRejected, __ATOMIC_RELAXED), __atomic_load_n(&apiJoinError, __ATOMIC_RELAXED),
        __atomic_load_n(&wakeSignals, __ATOMIC_RELAXED), __atomic_load_n(&idlePolls, __ATOMIC_RELAXED),
        __atomic_load_n(&activePolls, __ATOMIC_RELAXED), __atomic_load_n(&countryGetsOk, __ATOMIC_RELAXED),
        __atomic_load_n(&countryGetsFailed, __ATOMIC_RELAXED), __atomic_load_n(&countryGetLength, __ATOMIC_RELAXED),
        __atomic_load_n(&linkedShortTimeouts, __ATOMIC_RELAXED), __atomic_load_n(&linkedLongTimeouts, __ATOMIC_RELAXED),
        __atomic_load_n(&dhcpRequests, __ATOMIC_RELAXED), __atomic_load_n(&dhcpRenewRequests, __ATOMIC_RELAXED),
        __atomic_load_n(&dhcpAcks, __ATOMIC_RELAXED), __atomic_load_n(&dhcpNaks, __ATOMIC_RELAXED),
        (unsigned long long)__atomic_load_n(&dhcpLastRenewMs, __ATOMIC_RELAXED),
        (unsigned long long)__atomic_load_n(&dhcpLastAckMs, __ATOMIC_RELAXED),
        __atomic_load_n(&inputHanded, __ATOMIC_RELAXED),
        (unsigned long long)__atomic_load_n(&inputAccounted, __ATOMIC_RELAXED),
        __atomic_load_n(&inputStalls, __ATOMIC_RELAXED),
        __atomic_load_n(&stallRecoveries, __ATOMIC_RELAXED),
        __atomic_load_n(&bootRetries, __ATOMIC_RELAXED),
        rx, tx, ring, link, failDump, stallDump, message);
    if (n <= 0 || size_t(n) >= room) return 0;
    unsigned used = n;
    const unsigned count = __atomic_load_n(&bootCount, __ATOMIC_ACQUIRE);
    if (consumeLogs) {
        if (count >= kBootMsgCap && nextMessage <= count - kBootMsgCap) nextMessage = count - (kBootMsgCap - 1);
        for (unsigned i = 0; nextMessage <= count && i < 8; ++i) {
            const auto &record = bootMessages[(nextMessage - 1) % kBootMsgCap];
            if (__atomic_load_n(&record.seq, __ATOMIC_ACQUIRE) != nextMessage) break;
            char copy[sizeof(record.line)]; memcpy(copy, record.line, sizeof(copy)); copy[sizeof(copy) - 1] = 0;
            if (__atomic_load_n(&record.seq, __ATOMIC_ACQUIRE) != nextMessage) break;
            const int bytes = snprintf(text + used, room - used, "OPD2404 radio log %u %s\n", nextMessage, copy);
            if (bytes <= 0 || size_t(bytes) >= room - used) break;
            used += bytes; ++nextMessage;
        }
    } else if (count) {
        unsigned start = count > maxRecentLogs ? count - maxRecentLogs + 1 : 1;
        if (count >= kBootMsgCap && start <= count - kBootMsgCap) start = count - (kBootMsgCap - 1);
        for (unsigned seq = start; seq <= count; ++seq) {
            const auto &record = bootMessages[(seq - 1) % kBootMsgCap];
            if (__atomic_load_n(&record.seq, __ATOMIC_ACQUIRE) != seq) continue;
            char copy[sizeof(record.line)]; memcpy(copy, record.line, sizeof(copy)); copy[sizeof(copy) - 1] = 0;
            if (__atomic_load_n(&record.seq, __ATOMIC_ACQUIRE) != seq) continue;
            const int bytes = snprintf(text + used, room - used, "OPD2404 radio log %u %s\n", seq, copy);
            if (bytes <= 0 || size_t(bytes) >= room - used) break;
            used += bytes;
        }
    }
    return used;
}
extern "C" unsigned opd2404_wifi_report(char *text, size_t room) {
    return formatWifiReport(text, room, true, 0);
}
extern "C" unsigned opd2404_wifi_sysctl_report(char *text, size_t room) {
    return formatWifiReport(text, room, false, 24);
}
extern "C" int cai_wlan_factory_cal(unsigned,unsigned,uint32_t,uint32_t,nw_factory_fw *,nw_factory_fw *);
static int traceCal(unsigned bv,unsigned cv,uint32_t b,uint32_t c,nw_factory_fw *f,nw_factory_fw *r){
    if(caiOdmProfile(bv,cv,b,c)){
        if(!f || !r || f==r)return -22;
        *f=nw_factory_fw{"bdwlan.elf",88860};
        *r=nw_factory_fw{"regdb.bin",24278};
        IOLog("cai-wlan-worker: calibration valid=0/2 board=ff chip=2 odm=23926 rc=0\n");
        return 0;
    }
    int rc=cai_wlan_factory_cal(bv,cv,b,c,f,r);
    IOLog("cai-wlan-worker: calibration valid=%u/%u board=%x chip=%x rc=%d\n",bv,cv,b,c,rc);
    return rc;
}
extern "C" void opd2404_wifi_start() {
    setStage(1);
    auto map = [](uint32_t address, unsigned bytes) -> IOMemoryMap * {
        auto *region = IODeviceMemory::withRange(address, bytes);
        auto *mapping = region ? region->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
        OSSafeReleaseNULL(region); return mapping;
    };
    OSSharedPtr<IOMemoryMap> config(map(0x60100000, 0x1000), OSNoRetain);
    OSSharedPtr<IOMemoryMap> bar(map(0x60400000, 0x200000), OSNoRetain);
    OSSharedPtr<IOMemoryMap> route(map(0x01c00000,0x3000),OSNoRetain);
    OSSharedPtr<IOMemoryMap> root(map(kPcie0DbiBase,0x2000),OSNoRetain);
    if (!config || !bar || !route || !root) {
        IOLog("cai-wlan-worker: ath12k failed to map PCIe config/BAR0\n");
        return;
    }
    gCfg = reinterpret_cast<volatile uint32_t *>(config->getVirtualAddress());
    auto *registers = reinterpret_cast<volatile uint32_t *>(bar->getVirtualAddress());
    (void)bar.detach();
    bootRegs = registers;
    publishMac();
    const uint8_t *image = nullptr; size_t bytes = 0;
    setStage(2);
    for (unsigned attempts = 0; attempts < 180 && pFwGet("amss.bin", &image, &bytes); ++attempts) IOSleep(500);
    if (!image || !bytes) {
        IOLog("cai-wlan-worker: ath12k amss.bin firmware unavailable\n");
        return;
    }
    static const lx_platform platform = {pNow, pSleep, pPoll, pLog, pHalt, hAlloc, hFree, pDmaAlloc,
        pDmaFree, pDmaMap, pDmaSync, pFwGet, pNowNs, pBootNs, pBusyDelayUs, _disable_preemption, _enable_preemption};
    static nw_board board{};
    board.bar = const_cast<uint32_t *>(registers);
    board.bar_len = 0x200000; board.device_id = 0x1107; board.irq_base = 1000;
    board.cfg_read = pCfgRead; board.cfg_write = pCfgWrite; board.msi_target = pMsiTarget;
    board.factory_cal = traceCal;
    nw_wifi_set_platform(&platform);
    // cfg80211 binds its nl80211 dispatch during nw_wifi_start. The
    // Darwin control endpoint must already provide its send callback.
    runtimeResult = controlStart();
    if (runtimeResult) {
        native_wifi_logf(3, "wifi: control endpoint registration failed: %d", runtimeResult);
        IOLog("cai-wlan-worker: ath12k control endpoint registration failed: %d\n", runtimeResult);
        return;
    }
    constexpr unsigned kMaxBootAttempts = 1;
    constexpr uint64_t kBootTimeoutMs = 25000;
    bool driverReady = false;
    for (unsigned attempt = 1; attempt <= kMaxBootAttempts && !driverReady; ++attempt) {
        if (attempt > 1) {
            __atomic_add_fetch(&bootRetries, 1u, __ATOMIC_RELAXED);
            setStage(2); // Keep sysctl off BAR0 while PCIe0 resets.
            gCfg[1] = (gCfg[1] & 0xffff) & ~4u;
            __asm__ volatile("dsb sy" ::: "memory");
            if (!opd2404_wifi_retrain_pci || !opd2404_wifi_retrain_pci()) {
                IOLog("cai-wlan-worker: ath12k boot retry %u PCIe retrain failed\n", attempt);
                continue;
            }
        }
        if (!arenaInit() || gCfg[0] != 0x110717cb || (gCfg[4] & ~15u) != 0x60400000 ||
            (gCfg[1] & 6) != 2 || !findCaps()) {
            IOLog("cai-wlan-worker: ath12k attempt %u preflight failed ep=%08x bar=%08x cmd=%04x\n",
                  attempt, gCfg[0], gCfg[4], gCfg[1] & 0xffff);
            continue;
        }
        bhiOffset = registers[0x28 / 4];
        if (!bhiOffset || (bhiOffset & 3) || bhiOffset > 0x200000 - 0x40) {
            IOLog("cai-wlan-worker: ath12k attempt %u invalid bhiOffset=0x%x\n", attempt, bhiOffset);
            continue;
        }
        // The isolated WLAN context owns a 96 MiB stage-1 DMA window. All MSI
        // writes land in the reserved first page while the driver polls its rings.
        auto *parf=reinterpret_cast<volatile uint32_t *>(route->getVirtualAddress());
        auto *dbi=reinterpret_cast<volatile uint32_t *>(root->getVirtualAddress());
        for(unsigned i=0;i<256;++i){
            if(parf[0x2000/4+i]!=(i==21?0x01000100u:0u)){
                IOLog("cai-wlan-worker: route mismatch slot=%u\n",i);return;
            }
        }
        if(!cai_wlan_isolated() || parf[0x2c00/4] || (dbi[1]&7)!=6 ||
           (gCfg[1]&7)!=2 || gCfg[0]!=0x110717cb || registers[(bhiOffset+0x28)/4]!=0){
            IOLog("cai-wlan-worker: DMA preflight refused\n");return;
        }
        gCfg[1] = (gCfg[1] & 0xffff) | 6;
        __asm__ volatile("dsb sy" ::: "memory");
        if ((gCfg[1] & 6) != 6) {
            IOLog("cai-wlan-worker: ath12k attempt %u failed to enable bus master cmd=%04x\n", attempt, gCfg[1] & 0xffff);
            continue;
        }
        board.msi_cap = gMsiCap;
        nw_wifi_stats.stage = 0;
        nw_wifi_stats.last_err = 0;
        setStage(3);
        runtimeResult = nw_wifi_start(&platform, &board);
        if (runtimeResult) {
            gCfg[1] = (gCfg[1] & 0xffff) & ~4u;
            __asm__ volatile("dsb sy" ::: "memory");
            IOLog("cai-wlan-worker: ath12k attempt %u nw_wifi_start failed err=%d ee=%x bhi=%x\n",
                  attempt, runtimeResult, bootRegs[(bhiOffset + 0x28) / 4], bootRegs[(bhiOffset + 0x2c) / 4]);
            continue;
        }
        setStage(4);
        nw_wifi_irq_mode(0);
        const uint64_t bootStartMs = pNow();
        unsigned lastDriver=UINT32_MAX;
        while (!driverReady) {
            const int busy = nw_wifi_step();
            if(lastDriver!=nw_wifi_stats.stage){
                lastDriver=nw_wifi_stats.stage;
                IOLog("cai-wlan-worker: driver=%u err=%d ee=%x dmaKiB=%u fail=%u\n",lastDriver,nw_wifi_stats.last_err,registers[(bhiOffset+0x28)/4],unsigned(gArena.peak/1024),gArena.failures);
            }
            if (nw_wifi_stats.stage >= 4) {
                nw_wifi_status st{}; nw_wifi_status_get(&st);
                // Keep servicing the radio even if the BSD interface fails to register.
                driverReady = true;
                if (sheng_wifi_net_start(st.mac)) {
                    const int scan = opd2404_wifi_background_scan();
                    IOLog("cai-wlan-worker: ath12k en0 published attempt=%u ms=%llu scan_rc=%d\n",
                          attempt, (unsigned long long)(pNow() - bootStartMs), scan);
                } else {
                    IOLog("cai-wlan-worker: ath12k en0 registration failed\n");
                }
                break;
            }
            const uint64_t elapsed = pNow() - bootStartMs;
            const uint32_t curEe = bootRegs[(bhiOffset + 0x28) / 4];
            // MHI EE 4 = RDDM (crash dump), EE >= 8 = dead/unmapped link (0xffffffff).
            const bool fwDead = elapsed >= 5000 && (curEe == 4 || curEe >= 8);
            if (elapsed >= kBootTimeoutMs || fwDead) {
                IOLog("cai-wlan-worker: ath12k attempt %u bringup %s after %llu ms (driver=%u err=%d ee=%x bhi=%x)\n",
                      attempt, fwDead ? "firmware fault" : "timed out",
                      (unsigned long long)elapsed, nw_wifi_stats.stage, nw_wifi_stats.last_err,
                      curEe, bootRegs[(bhiOffset + 0x2c) / 4]);
                IOLog("cai-wlan-worker: timeout peak=%u fail=%u polls=%u\n",unsigned(gArena.peak/1024),gArena.failures,unsigned(activePolls));
                nw_wifi_stop();
                gCfg[1] = (gCfg[1] & 0xffff) & ~4u;
                __asm__ volatile("dsb sy" ::: "memory");
                break;
            }
            if (busy) {
                thread_yield_to_preemption();
            } else {
                __atomic_add_fetch(&activePolls, 1u, __ATOMIC_RELAXED);
                waitForRadio(1);
            }
        }
    }
    if (!driverReady) {
        IOLog("cai-wlan-worker: ath12k failed to publish after %u attempts (stage=%u driver=%u err=%d)\n",
              kMaxBootAttempts, __atomic_load_n(&runtimeStage, __ATOMIC_ACQUIRE),
              nw_wifi_stats.stage, nw_wifi_stats.last_err);
        return;
    }
    gMsiDbi=reinterpret_cast<volatile uint32_t *>(root->getVirtualAddress());
    msiProgramAndAttach();
    if (gMsiLineAttached) (void)root.detach(); // permanent registration, no detach ABI
    IOLog("cai-msi: attach=%d isolated=%u\n",gMsiAttachRc,unsigned(cai_wlan_isolated()));
    uint32_t diagnostics = 0;
    PE_parse_boot_argn("log-wifi", &diagnostics, sizeof diagnostics);
    uint32_t reportedRecoveries = 0;
    bool reportedStorm = false, reportedFallback = false;
    uint64_t nextMsiReport=pNow()+10000;
    uint64_t quietSince = 0;
    uint64_t nextDpSnap = 0;
    uint64_t nextDpRefresh = 0;
    uint32_t quietState = UINT32_MAX;
    unsigned lastWake = 0;
    bool prevUp = false;
    uint64_t upSinceMs = 0;
    unsigned upStartFrames = 0, upStartDhcpReq = 0;
    unsigned linkEpoch = 0;
    int prevResult = 0;
    uint64_t idleScanAt = 0;
    unsigned lastScans = 0;
    bool wasConnected = false;
    for (;;) {
        maybeActivateMsiMode();
        const int busy = nw_wifi_step();

        bool awdl = false;
        if (driverReady) {
            static bool lastAsleep, active;
            static uint64_t sampleAt, retryAt, reportAt, errorAt;
            const uint64_t now = pNow();
            const bool asleep = opd2404_gop_asleep();
            nw_wifi_status st{};
            nw_wifi_status_get(&st);
            const bool up = st.state == NW_STA_UP;
            const int userPs = __atomic_load_n(&gWifiPsWanted, __ATOMIC_ACQUIRE);
            const bool ps = opd2404_wifi_get_powersave() != 0;
            const bool waiting = caiDhcpWaiting();
            const bool eligible = caiWantPs(up, userPs, asleep, false, waiting);
            // This policy samples AWDL only on the worker. Do not copy all peers on each
            // frame. Refresh immediately before a transition into BMPS.
            if (now >= sampleAt || asleep != lastAsleep ||
                (eligible && !ps && !active && !gWifiPsFallbackCam && now >= retryAt)) {
                static nw_wifi_awdl_status status{};
                const bool pending = opd2404_awdl_sample(now, &status);
                sampleAt = now + 250u;
                const bool next = pending || status.enabled || status.sync_enabled;
                if ((next != active || asleep != lastAsleep) && caiWifiReport(reportAt, now))
                    UNIXNU_FIX_LOG("Stage-3","AWDL",
                        "screen_off=%u sta_linked=%u active=%u sync=%u peers=%u psf=%u/%u data=%u/%u",
                        unsigned(asleep),unsigned(up),unsigned(next),unsigned(status.sync_enabled),
                        unsigned(status.peer_count),status.tx_psf,status.rx_psf,status.tx_data,status.rx_data);
                active = next;
                lastAsleep = asleep;
            }
            // Only kPower drives the paired AWDL sleep/resume state machine.
            awdl = active;
            const bool want = caiWantPs(up,userPs,asleep,awdl,waiting);
            if (!up) {
                __atomic_store_n(&gWifiPsActive, 0, __ATOMIC_RELEASE);
                retryAt = 0;
            } else if (want != ps && !gWifiPsFallbackCam && now >= retryAt) {
                const int rc = applyStationPowerSaveOnWorker(want);
                retryAt = rc ? now + 500u : 0;
                if (rc && caiWifiReport(errorAt, now))
                    UNIXNU_FIX_FALLBACK("Stage-3","WiFi","BMPS",
                        "want=%u actual=%d awdl=%u dhcp=%u rc=%d", unsigned(want),
                        opd2404_wifi_get_powersave(),unsigned(awdl),unsigned(waiting),rc);
            }
        }
        if (driverReady) {
            const uint64_t nowSnap = pNow();
            if (nowSnap >= nextDpSnap) {
                nextDpSnap = nowSnap + (opd2404_gop_asleep() ? 2500u : 500u);
                if (nowSnap>=nextMsiReport) {
                    nextMsiReport=nowSnap+10000;
                    const bool storm = __atomic_load_n(&gMsiStorm,__ATOMIC_RELAXED);
                    const bool fallback = gMsiRecoveries && !gMsiAttached;
                    if (diagnostics || storm != reportedStorm || fallback != reportedFallback || gMsiRecoveries != reportedRecoveries) {
                        IOLog("cai-msi: mode=%u irq=%u nonempty=%u storm=%u fallback=%u polls=%u/%u\n",
                            unsigned(gMsiAttached),__atomic_load_n(&gMsiCount,__ATOMIC_RELAXED),
                            __atomic_load_n(&gMsiGood,__ATOMIC_RELAXED),unsigned(storm),
                            gMsiRecoveries,__atomic_load_n(&idlePolls,__ATOMIC_RELAXED),__atomic_load_n(&activePolls,__ATOMIC_RELAXED));
                        reportedStorm = storm;
                        reportedFallback = fallback;
                        reportedRecoveries = gMsiRecoveries;
                    }
                }
                nw_wifi_status st{}; nw_wifi_status_get(&st);
                const bool recordFailure = st.result != 0 && st.result != prevResult && !dpFailDump[0];
                // Only the worker can sample the link. Keep the sysctl cache populated
                // without formatting four status strings on every station check.
                const bool sampled = diagnostics || recordFailure || nowSnap >= nextDpRefresh;
                if (sampled) {
                    snapshotDpState();
                    nextDpRefresh = nowSnap + 10000;
                }
                // Refresh a disconnected station before the 60 s UI cache expires.
                if (st.state != NW_STA_IDLE || lastScans != nw_wifi_stats.scans) {
                    lastScans = nw_wifi_stats.scans;
                    wasConnected = st.state >= NW_STA_AUTH;
                    idleScanAt = nowSnap + (wasConnected ? 1500 : 30000);
                } else if (nowSnap >= idleScanAt && !awdl && !opd2404_gop_asleep()) {
                    const int rc = opd2404_wifi_background_scan();
                    IOLog("cai-wlan-worker: idle scan rc=%d after_link=%u\n",rc,unsigned(wasConnected));
                    idleScanAt = nowSnap + 30000;
                    wasConnected = false;
                }
                if (recordFailure) {
                    char buf[sizeof(dpFailDump)]{};
                    snprintf(buf, sizeof(buf),
                        "OPD2404 ath12k fail: res=%d assoc_ok=%u rx=[%s] tx=[%s] ring=[%s]\n",
                        st.result, __atomic_load_n(&apiAccepted, __ATOMIC_RELAXED),
                        dpRxState, dpTxReasons, dpRingState);
                    __atomic_add_fetch(&dpSnapGen, 1u, __ATOMIC_ACQ_REL);
                    memcpy(dpFailDump, buf, sizeof(dpFailDump));
                    __atomic_add_fetch(&dpSnapGen, 1u, __ATOMIC_RELEASE);
                }
                prevResult = st.result;
                if (st.state == NW_STA_UP) {
                    const unsigned currentEpoch=cai_link_epoch();
                    if (!prevUp || currentEpoch!=linkEpoch) {
                        linkEpoch=currentEpoch;
                        prevUp = true;
                        upSinceMs = nowSnap;
                        upStartFrames = nw_wifi_stats.frames;
                        upStartDhcpReq = gLinkAttempts;
                    }
                    if (caiDhcpClose(nowSnap, false))
                        UNIXNU_FIX_FALLBACK("Stage-R2","DHCP","timeout",
                            "fast_window_ms=15000 attempts=%u epoch=%u",
                            __atomic_load_n(&dhcpAttempts,__ATOMIC_RELAXED)-upStartDhcpReq, linkEpoch);
                    const unsigned curFrames = nw_wifi_stats.frames;
                    const unsigned curDhcp = __atomic_load_n(&dhcpAttempts, __ATOMIC_RELAXED);
                    const bool stalled = caiLeaseStalled(nowSnap-upSinceMs,curDhcp-upStartDhcpReq,curFrames-upStartFrames,
                        __atomic_load_n(&stallRecoveries,__ATOMIC_RELAXED));
                    // Capture the live rings before cai_drop_stalled tears down the station.
                    if (stalled && !sampled) snapshotDpState();
                    if (stalled && cai_drop_stalled(linkEpoch)) {
                        char buf[sizeof(dpStallDump)]{};
                        snprintf(buf, sizeof(buf),
                            "OPD2404 ath12k stall: assoc_ok=%u dhcp=%u/%u rx=[%s] tx=[%s] ring=[%s] link=[%s]\n",
                            __atomic_load_n(&apiAccepted, __ATOMIC_RELAXED),
                            curDhcp, __atomic_load_n(&dhcpAcks, __ATOMIC_RELAXED),
                            dpRxState, dpTxReasons, dpRingState, dpLinkState);
                        __atomic_add_fetch(&dpSnapGen, 1u, __ATOMIC_ACQ_REL);
                        memcpy(dpStallDump, buf, sizeof(dpStallDump));
                        __atomic_add_fetch(&dpSnapGen, 1u, __ATOMIC_RELEASE);
                        __atomic_add_fetch(&stallRecoveries,1u,__ATOMIC_RELAXED);
                        IOLog("cai-wlan-worker: lease stalled attempts=%u rx=0 disconnect\n",curDhcp-upStartDhcpReq);
                        opd2404_wifi_notify_link_lost(3);
                        prevUp=false;
                    }
                } else {
                    prevUp=false;
                }
            }
        }
        if (busy) {
            quietSince = 0;
            thread_yield_to_preemption();
        } else {
            nw_wifi_status station{};
            if (driverReady) nw_wifi_status_get(&station);
            const bool idle = driverReady && (station.state == NW_STA_IDLE || station.state == NW_STA_OFF);
            const bool linked = driverReady && station.state == NW_STA_UP;
            const bool dispAsleep = opd2404_gop_asleep();
            const bool dhcpFast = linked && caiDhcpWaiting();
            unsigned maxMs = caiRadioWait(gMsiAttached,dispAsleep,idle,linked,dhcpFast,awdl);
            if (!gMsiAttached && !dhcpFast && !awdl && (linked || idle)) {
                const unsigned wake = __atomic_load_n(&wakeSignals, __ATOMIC_RELAXED);
                const uint64_t now = pNow();
                if (!quietSince || wake != lastWake || quietState != station.state) quietSince = now;
                lastWake = wake;
                quietState = station.state;
                // An unassociated station has no inbound IP traffic. Once
                // quiet, let scan/control work or its timer end the longer wait.
                // Preserve the receive latency of an associated station.
                if (idle && now - quietSince >= 128) {
                    maxMs = 16;
                    // A quiet fallback is eligible only after verified MSI delivery.
                    // A silent unassociated radio commonly exits MSI mode after
                    // 512 ms. Its interrupt line still wakes waitForRadio. Keep
                    // a shorter watchdog while awake in case an IRQ is lost.
                    if (now - quietSince >= 512 && gMsiLineAttached &&
                        gMsiRecoveries && !__atomic_load_n(&gMsiStorm, __ATOMIC_ACQUIRE) &&
                        !__atomic_load_n(&gMsiPending, __ATOMIC_ACQUIRE) &&
                        station.result == NW_RES_OK && !nw_wifi_stats.last_err && nextDpSnap > now) {
                        const uint64_t remaining = nextDpSnap - now;
                        const unsigned cap = dispAsleep ? 96u : 40u;
                        maxMs = remaining < cap ? static_cast<unsigned>(remaining) : cap;
                    }
                }
                if (linked && now - quietSince >= 32) {
                    maxMs = dispAsleep ? ((now - quietSince >= 250) ? 100u : 12u) : 4u;
                }
            } else {
                quietSince = 0;
            }
            __atomic_add_fetch(idle ? &idlePolls : &activePolls, 1u, __ATOMIC_RELAXED);
            const unsigned timedOut = waitForRadio(maxMs);
            if (linked && timedOut)
                __atomic_add_fetch(timedOut == 1 ? &linkedShortTimeouts : &linkedLongTimeouts, 1u, __ATOMIC_RELAXED);
        }
    }
}

extern "C" bool cai_network_stack();
extern "C" void sheng_wifi_probe(){
    publishMac();
    if (!cai_network_stack()) IOLog("cai-net: enumeration failed\n");
}

extern "C" void cai_station_trace(unsigned op,int rc,unsigned detail){
    static unsigned count, joins, bands, channels, auth;
    unsigned *budget = op>=310 ? &auth : op==208 ? &channels : op>=300 ? &joins : op==107 || op==108 ? &bands : &count;
    if(__atomic_add_fetch(budget,1u,__ATOMIC_RELAXED)<=60)
        IOLog("cai-wlan-worker: station op=%u rc=%d detail=%u\n",op,rc,detail);
}

extern "C" void cai_wifi_display_changed() {
    // The display publishes its state first. Wake the worker through its static
    // event, including the window between its state check and assert_wait_timeout.
    if (__atomic_load_n(&runtimeStage, __ATOMIC_ACQUIRE) == 4) sheng_wifi_wake();
}

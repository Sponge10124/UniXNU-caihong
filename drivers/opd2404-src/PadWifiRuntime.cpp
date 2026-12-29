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
#include "PadAth12kCallbacks.inc"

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
    if (gMsiAttached && (fault || now-gMsiSeenMs>=512)) {
        gMsiAttached=false;
        nw_wifi_irq_mode(0);
        gMsiArmedAt=good;
        ++gMsiRecoveries;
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
extern "C" void opd2404_wifi_dhcp(bool out, unsigned type, bool hasAddress) {
    if (out && (type==1 || type==3)) __atomic_add_fetch(&dhcpAttempts,1u,__ATOMIC_RELAXED);
    if (out && type == 3) {
        __atomic_add_fetch(&dhcpRequests, 1u, __ATOMIC_RELAXED);
        if (hasAddress) {
            __atomic_store_n(&dhcpLastRenewMs, pNow(), __ATOMIC_RELAXED);
            __atomic_add_fetch(&dhcpRenewRequests, 1u, __ATOMIC_RELAXED);
        }
    } else if (!out && (type == 5 || type == 6)) {
        if (type == 5) __atomic_store_n(&dhcpLastAckMs, pNow(), __ATOMIC_RELAXED);
        __atomic_add_fetch(type == 5 ? &dhcpAcks : &dhcpNaks, 1u, __ATOMIC_RELAXED);
    }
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
                    static const uint32_t first[]={2412,2417,2422,2427,2432,2437,2442,2447,2452,2457,2462,2467,2472,5180,5200,5220,5240,5745,5765,5785,5805,5825};
                    const int scan = nw_wifi_scan_frequencies(nullptr,0,first,sizeof(first)/sizeof(first[0]));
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
    uint64_t nextMsiReport=pNow()+10000;
    uint64_t quietSince = 0;
    uint64_t nextDpSnap = 0;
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
        if (driverReady) {
            const uint64_t nowSnap = pNow();
            if (nowSnap >= nextDpSnap) {
                nextDpSnap = nowSnap + 500;
                if (nowSnap>=nextMsiReport) {
                    nextMsiReport=nowSnap+10000;
                    IOLog("cai-msi: mode=%u irq=%u nonempty=%u storm=%u fallback=%u polls=%u/%u\n",
                        unsigned(gMsiAttached),__atomic_load_n(&gMsiCount,__ATOMIC_RELAXED),
                        __atomic_load_n(&gMsiGood,__ATOMIC_RELAXED),unsigned(__atomic_load_n(&gMsiStorm,__ATOMIC_RELAXED)),
                        gMsiRecoveries,__atomic_load_n(&idlePolls,__ATOMIC_RELAXED),__atomic_load_n(&activePolls,__ATOMIC_RELAXED));
                }
                snapshotDpState();
                nw_wifi_status st{}; nw_wifi_status_get(&st);
                // Refresh a disconnected station before the 60 s UI cache expires.
                if (st.state != NW_STA_IDLE || lastScans != nw_wifi_stats.scans) {
                    lastScans = nw_wifi_stats.scans;
                    wasConnected = st.state >= NW_STA_AUTH;
                    idleScanAt = nowSnap + (wasConnected ? 1500 : 30000);
                } else if (nowSnap >= idleScanAt && !opd2404_gop_asleep()) {
                    static const uint32_t first[]={2412,2417,2422,2427,2432,2437,2442,2447,2452,2457,2462,2467,2472,5180,5200,5220,5240,5745,5765,5785,5805,5825};
                    const int rc = nw_wifi_scan_frequencies(nullptr,0,first,sizeof(first)/sizeof(first[0]));
                    IOLog("cai-wlan-worker: idle scan rc=%d after_link=%u\n",rc,unsigned(wasConnected));
                    idleScanAt = nowSnap + 30000;
                    wasConnected = false;
                }
                if (st.result != 0 && st.result != prevResult && !dpFailDump[0]) {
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
                        upStartDhcpReq = __atomic_load_n(&dhcpAttempts, __ATOMIC_RELAXED);
                    }
                    const unsigned curFrames = nw_wifi_stats.frames;
                    const unsigned curDhcp = __atomic_load_n(&dhcpAttempts, __ATOMIC_RELAXED);
                    if (caiLeaseStalled(nowSnap-upSinceMs,curDhcp-upStartDhcpReq,curFrames-upStartFrames,
                        __atomic_load_n(&stallRecoveries,__ATOMIC_RELAXED)) && cai_drop_stalled(linkEpoch)) {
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
            unsigned maxMs = gMsiAttached ? (dispAsleep ? 500u : (idle ? 250u : linked ? 32u : 1u)) : (idle ? 4u : 1u);
            if (!gMsiAttached && (linked || idle)) {
                const unsigned wake = __atomic_load_n(&wakeSignals, __ATOMIC_RELAXED);
                const uint64_t now = pNow();
                if (!quietSince || wake != lastWake || quietState != station.state) quietSince = now;
                lastWake = wake;
                quietState = station.state;
                // An unassociated station has no inbound IP traffic. Once
                // quiet, let scan/control work or its timer end the longer wait.
                // Preserve the receive latency of an associated station.
                if (idle && now - quietSince >= 128) maxMs = 16;
                if (linked && now - quietSince >= 32) maxMs = 4;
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

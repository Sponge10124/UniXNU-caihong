#!/usr/bin/env python3
"""Run the actual OPD2404 scan handler with synthetic clock, firmware and peers."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
src = root / "drivers/opd2404-src"
net = (src / "WifiNet.cpp").read_text()
awdl = (src / "XuanyuanWifiAwdl.cpp").read_text()


def part(text, first, after):
    start = text.index(first)
    return text[start:text.index(after, start)]


fixture = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include "nw_abi.h"
#include "WifiScan.h"
#include "WifiScanPolicy.h"
#define XY_AWDL_ENABLED 1
struct apple80211req { uint32_t req_len; uint8_t *req_data; };
using thread_call_param_t = void *;
using thread_call_t = void *;
constexpr unsigned kScanReq = 10, kScanTypeCached = 3, kEvScanDone = 10, kMillisecondScale = 1;
static unsigned gScanning, gResultsShown, scans, events, timers, count = 1;
static bool gPower = true, gJoinPending, gLinkSuppressed, online = true;
static int gLock = 1, scanError;
static nw_bss_info bss;
static nw_wifi_awdl_status peers;
static nw_wifi_status station;
static uint64_t nowMs = 10000, gLinkUpMs;
static sheng_wifi_air gAir;
static uint64_t continuous_ms() { return nowMs; }
static uint64_t mach_continuous_time() { return nowMs * 1000000; }
static void absolutetime_to_nanoseconds(uint64_t delta, uint64_t *out) { *out = delta; }
void nw_wifi_awdl_status_get(nw_wifi_awdl_status *out) { *out = peers; }
void nw_wifi_status_get(nw_wifi_status *out) { *out = station; }
int nw_wifi_bss_get(int i, nw_bss_info *out) { assert(!i); *out = bss; return 0; }
int nw_wifi_bss_count() { return count; }
int nw_wifi_scan_frequencies(const uint8_t *, size_t, const uint32_t *, size_t) {
    ++scans; return scanError;
}
static void post_event(int e, void *, unsigned) { assert(e == kEvScanDone); ++events; }
static void lck_mtx_lock(int) {}
static void lck_mtx_unlock(int) {}
static void caiResetReaders(uintptr_t) {}
static void *current_task() { return nullptr; }
static bool awdl_interface_enabled() { return online; }
static void sheng_wifi_wake() {}
static void *thread_call_allocate(void (*)(void *,void *),void *) { return &timers; }
static void clock_interval_to_deadline(unsigned t, int, uint64_t *end) { *end = nowMs + t; }
static void thread_call_enter_delayed(void *, uint64_t end) { assert(end > nowMs); ++timers; }
static void log(int, const char *, ...) {}
static void IOLog(const char *, ...) {}
static int copy_in(apple80211req &rq, void *p, size_t n) {
    memcpy(p, rq.req_data, n < rq.req_len ? n : rq.req_len); return 0;
}
'''
fixture += part(awdl, 'uint64_t gAwdlTcpAt;', 'bool isKeyAwdlCtrlType(')
fixture += part(awdl, 'extern "C" bool xuanyuan_wifi_awdl_recent_tcp(', '// A client can bind')
fixture += part(net, 'template<class GetAge>', '// A slot can disappear')
fixture += part(net, 'sheng_wifi_air gBroadcastAir;', '#endif')
fixture += part(net, 'void on_scan_done()', 'void on_connect_done(')
fixture += '''
int scan(apple80211req &rq, uint32_t type = kScanReq) {
    nw_wifi_status st = station;
    struct Out { uint8_t raw[5120]; } out{};
'''
fixture += part(net, 'case kScanReq: case kScanReqMultiple: {', 'case kAssociate:').split('{', 1)[1]
fixture += r'''
int main() {
    uint8_t packet[74]{};
    packet[12] = 0x86; packet[13] = 0xdd; packet[14] = 0x60;
    peers.enabled = peers.peer_count = 1;
    packet[20] = 17; noteAwdlTcp(packet, sizeof packet); assert(!xuanyuan_wifi_awdl_recent_tcp());
    packet[20] = 6; packet[0] = 1; noteAwdlTcp(packet, sizeof packet);
    packet[0] = 0; noteAwdlTcp(packet, 73); assert(!xuanyuan_wifi_awdl_recent_tcp());
    station.state = NW_STA_IDLE;
    uint8_t wire[2048]{};
    apple80211req rq{sizeof wire, wire};
    wire[0x44] = 1; wire[0x4c] = 1; wire[0x50] = SHENG_WIFI_CHANNEL_2GHZ;
    bss.freq_mhz = 2412; bss.age_ms = 700;
    auto air = [&] {
        auto prior = scans;
        assert(scan(rq) == 0 && scans == prior + 1 && gScanning == 1);
        on_scan_done();
    };
    auto protect = [&] { noteAwdlTcp(packet, sizeof packet); assert(xuanyuan_wifi_awdl_recent_tcp()); };
    auto fire = [] { cached_scan_done(nullptr, nullptr); };
    air(); air();  // No AWDL traffic: idle en0 scans normally.
    nowMs += 7000; protect();
    auto before = events;
    assert(scan(rq) == 0 && scan(rq) == 0 && scans == 2 && timers == 1 && gScanning == kCachePending);
    fire(); fire(); assert(events == before + 1 && !gScanning);
    // Cached answers never refresh the deadline of the real scan.
    nowMs = 29999; protect(); assert(!scan(rq) && timers == 2); fire();
    nowMs = 30000; air();
    wire[0x4c] = 6; air(); // new channel
    wire[0x4c] = 1; wire[16] = 1; air(); // directed
    wire[16] = 0; wire[8] = 2; air(); wire[8] = 0;
    assert(!scan(rq,86) && gScanning == 1); on_scan_done();
    gJoinPending = true; air(); gJoinPending = false;
    count = 0; air(); count = 1;
    bss.age_ms = SHENG_WIFI_RESCAN_MS; air(); bss.age_ms = 400;
    bss.freq_mhz = 2462; air(); bss.freq_mhz = 2412;
    peers.peer_count = 0; air(); peers.peer_count = 1;
    peers.enabled = 0; air(); peers.enabled = 1;
    online = false; air(); online = true;
    nowMs += 8000; assert(!xuanyuan_wifi_awdl_recent_tcp()); air();
    // A real directed scan supersedes a pending cached callback.
    protect(); assert(!scan(rq) && gScanning == kCachePending); before = events;
    wire[16] = 3; assert(!scan(rq) && gScanning == 1); fire();
    assert(events == before && gScanning == 1); on_scan_done();
    assert(events == before + 1); wire[16] = 0;
    // An immediate firmware refusal must not strand the earlier waiter.
    assert(!scan(rq) && gScanning == kCachePending); before = events;
    scanError = -1; wire[16] = 3; assert(scan(rq) == ENETDOWN); fire();
    assert(events == before + 1 && !gScanning); wire[16] = 0; scanError = 0;
    gPower = false; assert(scan(rq) == ENETDOWN); gPower = true;
    station.state = NW_STA_AUTH; assert(!scan(rq) && gScanning == kCachePending); fire();
    station.state = NW_STA_UP; assert(!scan(rq) && gScanning == kCachePending); fire();
    station.state = NW_STA_IDLE; wire[0x34] = 3; assert(!scan(rq) && !gScanning);
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='awdl-scan-') as path:
    exe = Path(path) / 'replay'
    subprocess.run(['xcrun', '--sdk', 'macosx', 'clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-I', root / 'build/ath12k-awdl-arm64e-ios18.6.2/opd2404/include',
                    '-I', root / 'board/device/package', '-x', 'c++', '-', '-o', exe],
                   input=fixture, text=True, check=True)
    subprocess.run([exe], check=True)
print('PASS OPD2404 AWDL scan coexistence, bounded reuse, directed scans and completion races')

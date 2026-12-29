#!/usr/bin/env python3
"""Replay AWDL session teardown and reentrant IPv6 notice callbacks offline."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
src = root / 'drivers/opd2404-src'
driver = (src / 'XuanyuanWifiAwdl.cpp').read_text()


def section(start, end):
    at = driver.index(start)
    return driver[at:driver.index(end, at)]


harness = r'''
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <string>
#include "WifiAwdlCore.h"
using ifnet_t = int;
#define user_addr_t uintptr_t
using u_short = unsigned short;
using IOLock = int;
using errno_t = int;
struct sockaddr {};
struct sockaddr_dl {
    uint8_t sdl_len, sdl_family;
    uint16_t sdl_index;
    uint8_t sdl_type, sdl_alen;
    uint8_t addr[6];
};
#define LLADDR(s) ((s)->addr)
constexpr unsigned AF_LINK = 18, IFT_ETHER = 6, IFF_UP = 1;
constexpr unsigned long SHENG_AWDL_SIOCSA80211 = 1, SHENG_AWDL_SIOCGA80211 = 2;
static unsigned held;
static IOLock control = 1, nodes = 2;
static void IOLockLock(IOLock *l) {
    assert(l && !(*l & held) && !(*l == 1 && (held & 2)));
    held |= *l;
}
static void IOLockUnlock(IOLock *l) { assert(l && (held & *l)); held &= ~*l; }
static uint64_t ticks = 10000;
static uint64_t mach_continuous_time() { return ++ticks; }
static void absolutetime_to_nanoseconds(uint64_t delta, uint64_t *ns) { *ns = delta; }
static void awdlLog(int, const char *, ...) {}
static void *IOMallocData(size_t n) { return malloc(n); }
static void IOFreeData(void *ptr, size_t) { free(ptr); }
static int copyin(uintptr_t, void *, size_t) { abort(); }
static int copyout(const void *, uintptr_t, size_t) { abort(); }
static int ifnet_index(ifnet_t) { return 1; }
static int ifnet_flags(ifnet_t) { return IFF_UP; }
static int ifnet_set_flags(ifnet_t, int, int) { return 0; }
static ifnet_t xuanyuan_awdl_ifnet() { return 1; }
static void xuanyuan_wifi_awdl_client_ready() { assert(!held); }
static nw_wifi_awdl_status hw;
void nw_wifi_awdl_status_get(nw_wifi_awdl_status *s) { *s = hw; }
static void xuanyuan_awdl_if_link(bool up) { assert(held == 1); hw.enabled = up; }
static std::string calls;
static void (*onPresence)();
static void (*onEvent)();
static int ifnet_notice_node_presence(ifnet_t, sockaddr *, int, int, int, uint8_t *) {
    assert(!held); calls += 'P';
    if (onPresence) {
        auto cb = onPresence; onPresence = nullptr; cb();
        return EIO; // failing old completion must not undo a re-posted peer
    }
    return 0;
}
static int ifnet_notice_node_absence(ifnet_t, sockaddr *) {
    assert(!held); calls += 'A'; return 0;
}
static void postAwdlEvent(void *, uint32_t, const void *, size_t) {
    if (!held && onEvent) {
        auto cb = onEvent; onEvent = nullptr; cb();
    }
}
'''
harness += section('struct apple80211req_awdl {', 'void awdlLog(')
harness += section('void opsSetLink(', 'void opsWake(')
harness += section('void opsPresenceDone(', 'const sheng_awdl_ops kAwdlOps')
harness += '''
const sheng_awdl_ops kAwdlOps = {
  nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, postAwdlEvent,
  opsSetLink, nullptr, nullptr, nullptr, opsPresenceDone
};
'''
harness += section('const sheng_awdl_errnos kAwdlErrnos', 'void onAwdlRx(')
harness += section('void onAwdlStateChanged(', 'void onAwdlBtCoexChanged(')
harness += section('int dispatchAwdlRequest(', 'int awdlIoctlRequest(')
harness += section('extern "C" bool xuanyuan_wifi_awdl_recent_tcp(', '// A client can bind')
harness += section('extern "C" void xuanyuan_wifi_awdl_radio_power(', 'extern "C" void xuanyuan_wifi_awdl_start(')
harness += r'''
static void set(int type, uint32_t value) {
    apple80211req_awdl rq{};
    rq.req_type = type;
    uint32_t bytes[] = {1, 2, value};
    assert(!dispatchAwdlRequest(SHENG_AWDL_SIOCSA80211, &rq, bytes, sizeof bytes));
    assert(!held);
}
static void syncOn() { set(SHENG_A80211_AWDL_SYNC_ENABLED, 1); }
static void syncOff() { set(SHENG_A80211_AWDL_SYNC_ENABLED, 0); }
static void postPeer() { set(SHENG_A80211_AWDL_PEER_PRESENCE, 0); }
static void restart() { syncOff(); syncOn(); postPeer(); }
static void service(uint8_t tag, bool remove) {
    apple80211req_awdl rq{};
    rq.req_type = SHENG_A80211_AWDL_PEER_SVC_REQ;
    uint8_t wire[41]{};
    wire[0] = 1; wire[10] = remove; wire[16] = 21;
    wire[20] = 1; wire[21] = 18; wire[23] = tag;
    assert(!dispatchAwdlRequest(SHENG_AWDL_SIOCSA80211, &rq, wire, sizeof wire));
    assert(!held);
}
int main() {
    static sheng_awdl_ioctl_state state;
    static sheng_awdl_nodes table;
    uint8_t mac[6] = {2, 0, 0, 0, 0, 1};
    gAwdlLock = &control; gAwdlNodeLock = &nodes;
    gAwdlState = &state; gAwdlNodes = &table; gAwdlStarted = true;
    sheng_awdl_state_init(&state, mac);
    hw.peer_count = 1; hw.peers[0].mac[0] = 2;
    // The 028 teardown followed a 41-byte service request, not an explicit
    // sync toggle. Only removing the last service should withdraw the route.
    service(1, false); service(2, false); postPeer(); onAwdlStateChanged(&hw);
    service(1, true);
    assert(state.sync_enabled && calls == "P" && table.node[0].seen);
    service(2, true); service(2, true);
    assert(!state.sync_enabled && calls == "PA" && !table.node[0].in_use);
    calls.clear();
    uint8_t tcp[74]{};
    tcp[12] = 0x86; tcp[13] = 0xdd; tcp[14] = 0x60; tcp[20] = 6;
    syncOn(); postPeer(); onAwdlStateChanged(&hw);
    assert(calls == "P" && table.node[0].seen);
    noteAwdlTcp(tcp, sizeof tcp);
    assert(xuanyuan_wifi_awdl_recent_tcp());
    const auto prior = ticks;
    // No disabled callback from radio. Withdrawal must precede the next session.
    syncOff(); assert(calls == "PA" && !table.node[0].in_use);
    syncOff(); assert(calls == "PA" && !xuanyuan_wifi_awdl_recent_tcp());
    syncOn(); noteAwdlTcp(tcp, sizeof tcp, prior);
    assert(!xuanyuan_wifi_awdl_recent_tcp());
    noteAwdlTcp(tcp, sizeof tcp); assert(xuanyuan_wifi_awdl_recent_tcp());
    // Re-enter while XNU is handling a presence. The next two notifications
    // must stay ordered, even when the old call eventually returns failure.
    calls.clear(); onPresence = restart; postPeer();
    assert(calls == "PAP" && table.node[0].announced && !table.node[0].failures);
    assert(!table.event_count && !table.event_drops && !gAwdlNodeDraining);
    // The worker reports an old empty table. A new session starts during
    // event delivery, so that stale snapshot must not clear the new address.
    nw_wifi_awdl_status empty{}; empty.enabled = 1;
    onEvent = [] { restart(); onAwdlStateChanged(&hw); };
    calls.clear(); onAwdlStateChanged(&empty);
    assert(calls == "AP" && table.node[0].announced && table.node[0].seen);
    // Actual loss in the same session still withdraws and re-announces.
    onAwdlStateChanged(&empty); onAwdlStateChanged(&hw); assert(calls == "APAP");
    calls.clear();
    xuanyuan_wifi_awdl_radio_power(0); xuanyuan_wifi_awdl_radio_power(0);
    postPeer(); assert(calls == "A" && !table.node[0].in_use);
    xuanyuan_wifi_awdl_radio_power(1); syncOn(); postPeer();
    assert(calls == "AP" && !xuanyuan_wifi_awdl_recent_tcp());
    set(SHENG_A80211_AWDL_OPER_MODE, SHENG_AWDL_OPER_MODE_SUSPENDED);
    assert(calls == "APA" && !table.node[0].in_use);
    // The production startup path allows allocation of the node table to fail.
    gAwdlNodeLock = nullptr; gAwdlNodes = nullptr;
    set(SHENG_A80211_AWDL_OPER_MODE, SHENG_AWDL_OPER_MODE_AUTO);
    syncOn(); postPeer(); syncOff(); xuanyuan_wifi_awdl_radio_power(0);
    assert(calls == "APA" && !held);
}
'''
with tempfile.TemporaryDirectory(prefix='awdl-session-') as td:
    exe = Path(td) / 'session'
    subprocess.run(['xcrun', '--sdk', 'macosx', 'clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-I', src, '-I', root / 'board/device/package',
                    '-I', root / 'build/ath12k-awdl-arm64e-ios18.6.2/opd2404/include',
                    '-x', 'c++', '-', '-o', exe], input=harness, text=True, check=True)
    subprocess.run([exe], check=True)
print('PASS OPD2404 AWDL teardown, reentrant peer notices, stale state, TCP activity and sleep')

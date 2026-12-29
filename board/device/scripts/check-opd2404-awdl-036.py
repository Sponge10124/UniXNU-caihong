#!/usr/bin/env python3
"""Replay the 036 AWDL/TCP recovery and scan paths offline. Optional build directory."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__:
    raise RuntimeError("Run without -O to enable all archive and kernel checks")

root = Path(__file__).resolve().parents[3]
driver = root / "drivers/ath12k-wifi-awdl/Ath12kWifi"
lib = root / "build/ath12k-awdl-arm64e-ios18.6.2/nw_mainline_awdl.a"


def replay(source, compiler, dialect, lang):
    with tempfile.TemporaryDirectory(prefix="awdl036-") as work:
        exe = Path(work) / "check"
        subprocess.run(["xcrun", "--sdk", "macosx", compiler, "-std=" + dialect,
                        "-fsanitize=address,undefined", "-I", driver / "include",
                        "-I", root / "board/device/package", "-x", lang, "-", "-o", exe],
                       input=source, text=True, check=True)
        subprocess.run([exe], check=True)


bridge = (driver / "src/nw_awdl_bridge.c").read_text()
replay(r"""
#include <stdbool.h>
#include <assert.h>
#include <string.h>
#include "nw_abi.h"
#include "nw_awdl_bridge.h"
static struct nw_awdl_dp_stats g_awdl_dp_stats;
""" + bridge[bridge.index("#define NW_AWDL_HWDP_MAX_PEERS"):bridge.index("struct nw_awdl_ba_rx_event {")] + r"""
#define NW_AWDL_DATA_RING_SLOTS 8u
struct nw_awdl_eth_slot { uint16_t len; uint8_t frame[128]; };
struct nw_awdl_runtime {
    struct {
        struct { unsigned rx_data, rx_data_dropped; } stats;
        uint64_t xfer_lock_until_ms;
        uint8_t self_mac[6];
    } proto;
    unsigned rx_tail, rx_count;
    struct nw_awdl_eth_slot rx_slots[NW_AWDL_DATA_RING_SLOTS];
    struct nw_awdl_hwdp_peer hwdp_peers[NW_AWDL_HWDP_MAX_PEERS];
    unsigned hwdp_active, hwdp_freq_mhz;
    uint64_t active_peer_boost_until_ms, hwdp_coex_hold_until_ms;
};
static uint32_t g_awdl_dp_mode=4;
#define nw_awdl_proto_note_rx_eth(...) 0
#define awdl_is_active_ipv6_uc_session(...) false
#define awdl_is_xfer_trigger_eth(...) false
#define awdl_is_fast_handshake_eth(...) false
#define nw_awdl_proto_peer_ready_on_chan_ex(...) false
""" + bridge[bridge.index("static void awdl_rx_enqueue_eth_locked("):bridge.index("int nw_awdl_data_rx_hook(")] + \
    bridge[bridge.index("static bool awdl_tx_slot_ready_locked("):bridge.index("static size_t awdl_build_delba_action(")] + r"""
static void test_receive_hint(void) {
    struct nw_awdl_runtime rt={.hwdp_active=1,.hwdp_freq_mhz=5745};
    struct nw_awdl_eth_slot tx={.len=74,.frame={4}};
    rt.proto.self_mac[0]=2;
    rt.hwdp_peers[0].used=1;
    rt.hwdp_peers[0].mac[0]=4;
    uint8_t rx[74]={2,0,0,0,0,0,4};
    awdl_rx_enqueue_eth_locked(&rt,rx,sizeof rx,1000,2437);
    assert(!awdl_tx_slot_ready_locked(&rt,&tx,5745,1001000));
    rx[0]=6; awdl_rx_enqueue_eth_locked(&rt,rx,sizeof rx,1000,5745);
    assert(!awdl_tx_slot_ready_locked(&rt,&tx,5745,1001000));
    rx[0]=2; awdl_rx_enqueue_eth_locked(&rt,rx,sizeof rx,1000,5745);
    assert(!awdl_tx_slot_ready_locked(&rt,&tx,2437,1001000));
    assert(!awdl_tx_slot_ready_locked(&rt,&tx,5745,999000));
    assert(awdl_tx_slot_ready_locked(&rt,&tx,5745,1025000));
    assert(!awdl_tx_slot_ready_locked(&rt,&tx,5745,1026000));
}
static uint8_t original[100];
static int reject, calls;
static int send_test(void *ctx, const uint8_t *frame, size_t n, int no_ack) {
    ++calls;
    assert(!no_ack && n==98 && frame[0]==0x08 && !memcmp(frame+1, original+1,23));
    assert(!memcmp(frame+24, original+26,74));
    return reject;
}
static void fail3(uint32_t ticket) {
    for (int i=0;i<3;i++) nw_awdl_tx_result(ticket,0);
}
int main(void) {
    test_receive_hint();
    uint8_t eth[74]={0};
    eth[12]=0x86;eth[13]=0xdd;eth[14]=0x60;eth[20]=6;
    uint32_t stale=awdl_new_ticket(1);
    struct nw_awdl_hwdp_peer p={.tx_ticket=awdl_new_ticket(1),.last_tcl_ms=1000};
    fail3(stale); fail3(awdl_new_ticket(2));
    for(int i=0;i<2;i++) nw_awdl_tx_result(p.tx_ticket,0);
    assert(!awdl_take_rescue(&p,1100,eth,sizeof eth));
    nw_awdl_tx_result(p.tx_ticket,1);
    nw_awdl_tx_result(p.tx_ticket,0);
    assert(!awdl_take_rescue(&p,1100,eth,sizeof eth));
    fail3(p.tx_ticket);
    eth[20]=17; assert(!awdl_take_rescue(&p,1100,eth,sizeof eth));
    eth[20]=6; eth[0]=1; assert(!awdl_take_rescue(&p,1100,eth,sizeof eth));
    eth[0]=0; p.kickout_pending=1; assert(!awdl_take_rescue(&p,1100,eth,sizeof eth));
    p.kickout_pending=0;
    assert(!awdl_take_rescue(&p,1100,eth,73));
    assert(awdl_take_rescue(&p,1100,eth,sizeof eth));
    assert(!awdl_take_rescue(&p,1400,eth,sizeof eth));
    fail3(p.tx_ticket);
    assert(!awdl_take_rescue(&p,1349,eth,sizeof eth));
    assert(awdl_take_rescue(&p,1350,eth,sizeof eth));
    fail3(p.tx_ticket);
    assert(!awdl_take_rescue(&p,999,eth,sizeof eth));
    assert(!awdl_take_rescue(&p,5001,eth,sizeof eth));
    uint8_t frame[sizeof original];
    for(unsigned i=0;i<sizeof frame;i++) original[i]=i;
    original[0]=0x88;
    memcpy(frame,original,sizeof frame);
    struct nw_awdl_hw_dp_ops ops={.tx_mgmt=send_test};
    reject=1;
    assert(!awdl_send_rescue(&ops,NULL,frame,sizeof frame));
    assert(!memcmp(frame,original,sizeof frame));
    reject=0;
    assert(awdl_send_rescue(&ops,NULL,frame,sizeof frame));
    assert(calls==2 && g_awdl_dp_stats.rescue_rejected==1 && g_awdl_dp_stats.rescue_queued==1);
    nw_awdl_rescue_complete(0); nw_awdl_rescue_complete(1);
    assert(g_awdl_dp_stats.rescue_done==1 && g_awdl_dp_stats.rescue_failed==1);
}
""", "clang", "gnu11", "c")

# Share 029's synthetic firmware and clock. Only replace the test inputs and
# switch on the shipping session-aware branch of the real scan handler.
base = Path(__file__).with_name("check-opd2404-awdl-029.py")
scope = {"__file__": str(base)}
exec(base.read_text().split("with tempfile.TemporaryDirectory(")[0], scope)
fixture = scope["fixture"].split("int main() {")[0]
replay("""
#define OPD_RUNTIME_033 1
constexpr unsigned kScanReqMultiple=86;
static bool xuanyuan_wifi_awdl_session_active() { return true; }
""" + fixture + r"""
int main() {
    station.state=NW_STA_IDLE;
    peers.enabled=peers.peer_count=1;
    bss.freq_mhz=2412; bss.age_ms=700;
    uint8_t wire[2048]{};
    apple80211req rq{sizeof wire,wire};
    auto air = [&] {
        unsigned prior=scans;
        assert(scan(rq,86)==0 && scans==prior+1 && gScanning==1);
        on_scan_done();
    };
    air(); // A preexisting BSS alone must not suppress fresh discovery.
    assert(scan(rq,86)==0 && scans==1 && gScanning==kCachePending);
    cached_scan_done(nullptr,nullptr);
    wire[8]=2; wire[16]=1; air(); // directed plus wildcard
    wire[56]=1; air();             // two directed names
    wire[8]=0; wire[0x19c]=1; air(); // targeted BSSID
    wire[0x19c]=0;
    nowMs+=SHENG_WIFI_RESCAN_MS; air();
    count=0; air();
}
""", "clang++", "c++17", "c++")

symbols = subprocess.check_output(["nm", "-go", lib], text=True)
for fn in ("submission_ticket", "tx_result", "rescue_complete"):
    for kind in ("T", "U"):
        assert f" {kind} _nwk_nw_awdl_{fn}\n" in symbols, (fn, kind)
if len(sys.argv) > 1:
    out = Path(sys.argv[1])
    assert (out / "work/tree/build/native-legacy-display" / lib.name).read_bytes() == lib.read_bytes()
    assert b"cai-awdl36: ba_confirmed=" in (out / "kernel.macho").read_bytes()
print("PASS AWDL 036 peer isolation, TCP rescue, QoS rollback, active-session scan freshness and archive hooks")

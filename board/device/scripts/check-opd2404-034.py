#!/usr/bin/env python3
"""Host verification suite for Build 034 fixes."""
from pathlib import Path
import subprocess as sp
import tempfile

assert __debug__
here = Path(__file__).resolve().parent
root = here.parents[2]

# 1. Verify compiled nw_mainline_awdl.a actually has dp_mode=4, -78 dBm (#0x4e), and 250 ms (#0xfa)
awdl_dir = root / "build/ath12k-awdl-arm64e-ios18.6.2"
bridge_o = awdl_dir / "nw_awdl_bridge.o"
proto_o = awdl_dir / "nw_awdl_proto.o"
assert bridge_o.is_file() and proto_o.is_file(), "Missing compiled AWDL objects"

data_sec = sp.check_output(["xcrun", "objdump", "-s", "-j", "__data", str(bridge_o)], text=True)
assert "58580000 04000000" in data_sec, f"Expected g_awdl_dp_mode=4 in nw_awdl_bridge.o __data:\n{data_sec}"

dis_preempt = sp.check_output(
    ["xcrun", "objdump", "-d", "--disassemble-symbols=_nwk_nw_awdl_bridge_preempt_roc", str(bridge_o)], text=True
)
assert "#0xfa" in dis_preempt and "#0x5dc" not in dis_preempt, "Expected 250ms (#0xfa) scan hold in compiled nw_awdl_bridge.o"

dis_elec = sp.check_output(
    ["xcrun", "objdump", "-d", "--disassemble-symbols=_nwk_nw_awdl_proto_recompute_election", str(proto_o)], text=True
)
assert "cmn\t" in dis_elec and "#0x4e" in dis_elec and "cmn\tw8, #0x41" not in dis_elec, "Expected -78 dBm (#0x4e) RSSI floor in compiled nw_awdl_proto.o"

# 2. Verify build_ath12k_awdl_portable.py hashes .d inputs & rebuild script replaces nw_mainline_awdl.a
portable_src = (root / "tools/build_ath12k_awdl_portable.py").read_text()
assert "inputs_sha256" in portable_src and "parse_depfile" in portable_src
rebuild_src = (root / "board/device/scripts/rebuild-opd2404-22G100-007.py").read_text()
assert "awdl_orig = t / 'build/native-legacy-display/nw_mainline_awdl.a'" in rebuild_src
assert ".replace(str(awdl_orig), str(awdl_upd))" in rebuild_src

# 3. Verify nw_awdl_bridge.c standalone dp_mode=4 keeps RXDMA mode 2 and same-ch sync_mode has no roc_offchan
bridge_src = (root / "drivers/ath12k-wifi-awdl/Ath12kWifi/src/nw_awdl_bridge.c").read_text()
assert "int want_rx_mode = (dp_mode == 3u || coex.connected) ? 0 : 2;" in bridge_src
assert "roc_ready_now ? (peer_count > 0u ? 2 : 1)" in bridge_src

# 4. Verify Metal Build 034 fixes (portrait renderDamage, on-chip GMEM DontCare clear, caiLoad/caiFb, gallerydraw34)
mm_src = (root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
assert "NMV2Texture *dmgRot = nm_v2_texture_gpu_rot_root(colorTextures[i]);" in mm_src
assert "dmgRot->_isCaiDisplayFramebuffer" in mm_src
assert "nm-opd-gallerydraw34:" in mm_src
assert "OPD_RUNTIME_033 && !OPD_RUNTIME_034" in mm_src

gmem_src = (root / "metal/NativeMetal-fuxi/cpp/pm4-a740/src/gmem_a740.cpp").read_text()
assert gmem_src.count("ci.load_action == NM_LOAD_ACTION_DONT_CARE && att_stores(ci.store_action)") >= 3

emit_src = (root / "metal/NativeMetal-fuxi/cpp/pm4-a740/src/emitter.cpp").read_text()
assert "(early_draw_count >= 4u || keep_t3_3d_loaded || caiLoad)" in emit_src
assert "plan.total_tiles >= 6u && plan.total_tiles <= 32u" in emit_src

# 5. Host ASan/UBSan test of OpdQuiet027 & OpdPosterBurst027 under OPD_RUNTIME_034
with tempfile.TemporaryDirectory() as td:
    wd = Path(td)
    exe = wd / "test-cadence-034"
    code = r'''
#include <cassert>
#include "OpdCadence027.h"
int main() {
    // 20 Hz idle portrait: 1.5 ms busy in 4 ms early wake (37.5% instant, 2% avg) every 50 ms
    // should qualify as quiet after 120 ms instead of resetting elapsed to 0 every 50 ms!
    OpdQuiet027 q{};
    bool becameQuiet = false;
    for (int i = 0; i < 6; ++i) {
        // 4 ms early-wake pulse (1.5 ms busy, instant=38%, avg=2%, latch=1)
        bool r1 = q.update(true, 4000000ull, 64000000ull, 1u, 2u, 38u, false, false, true, 1500000ull);
        // 46 ms quiet remainder (2x 23 ms ticks, instant=0%, avg=2%, latch=1)
        bool r2 = q.update(true, 23000000ull, 64000000ull, 1u, 2u, 0u, false, false, true, 0ull);
        bool r3 = q.update(true, 23000000ull, 64000000ull, 1u, 2u, 0u, false, false, true, 0ull);
        if (r1 || r2 || r3) becameQuiet = true;
    }
    assert(becameQuiet);
    // Two pulses within 40 ms cooldown MUST immediately reset elapsed to 0!
    assert(q.update(true, 4000000ull, 64000000ull, 1u, 2u, 38u, false, false, true, 1500000ull));
    assert(!q.update(true, 4000000ull, 64000000ull, 1u, 2u, 38u, false, false, true, 1500000ull));
    assert(q.elapsed == 0);
    // Real GPU longJob/fenceMiss MUST immediately reset elapsed to 0!
    for (int i = 0; i < 8; ++i)
        q.update(true, 20000000ull, 64000000ull, 1u, 1u, 5u, false, false, true, 0ull);
    assert(q.elapsed >= 120000000ull);
    assert(!q.update(true, 8000000ull, 64000000ull, 1u, 2u, 10u, true, false, true, 0ull));
    assert(q.elapsed == 0);
    // OpdPosterBurst027 allows 85 C (85000 mC) under 034 and still blocks >= 88 C (88000 mC)
    OpdPosterBurst027 pb{};
    assert(pb.update(4u, 16000000ull, true, false, 85000, 500u));
    assert(!pb.update(8u, 16000000ull, true, false, 88000, 500u));
    return 0;
}
'''
    sp.run([
        "xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
        "-DOPD_RUNTIME_032=1", "-DOPD_RUNTIME_033=1", "-DOPD_RUNTIME_034=1",
        "-I", str(root / "drivers/opd2404-src"),
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-x", "c++", "-", "-o", str(exe),
    ], input=code, text=True, check=True)
    sp.run([str(exe)], check=True)

print("check-opd2404-034 PASS (compiled AWDL binary + Metal 034 + ASan/UBSan cadence 034)")

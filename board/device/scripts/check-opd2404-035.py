#!/usr/bin/env python3
"""Host verification suite for Build 035 fixes."""
from pathlib import Path
import subprocess as sp
import tempfile

assert __debug__
here = Path(__file__).resolve().parent
root = here.parents[2]

# 1. Verify AirDrop Build 035 TQM SN=0 reset fix, DELBA, one-shot ADDBA, and immediate reply
bridge_src = (root / "drivers/ath12k-wifi-awdl/Ath12kWifi/src/nw_awdl_bridge.c").read_text()
assert "NEVER re-issue" in bridge_src and "awdl_build_delba_action" in bridge_src
assert "!peer->ba_attempts && peer->uc_tx_count == 0u" in bridge_src
assert "last_data_rx_freq == target_freq" in bridge_src
mac_src = (root / "drivers/ath12k-wifi-awdl/Ath12kWifi/out/ath12k-src/mac.c").read_text()
assert "arg->peer_new_assoc = is_new_assoc ? 1 : 0;" in mac_src
assert "bool is_new_peer = !g_awdl_dp.peers[free_idx].used;" in mac_src

# 2. Verify Metal Build 035 fixes (transient Stencil8 GMEM, VSC empty-tile DontCare clear/store, SYSMEM DontCare clear, pool zeroing, cap=1 exemption)
emit_src = (root / "metal/NativeMetal-fuxi/cpp/pm4-a740/src/emitter.cpp").read_text()
assert "r.depth_stencil.pixel_format == NM_FMT_STENCIL8" in emit_src
assert "rp.colors[0].layout == NM_LAYOUT_UBWC_4" in emit_src
assert "gmem_active_tiles <= 8u" in emit_src
assert "ca.load_action == NM_LOAD_ACTION_DONT_CARE" in emit_src

gmem_src = (root / "metal/NativeMetal-fuxi/cpp/pm4-a740/src/gmem_a740.cpp").read_text()
assert "#if OPD_RUNTIME_034 && !OPD_RUNTIME_035" in gmem_src
assert gmem_src.count("ci.load_action == NM_LOAD_ACTION_DONT_CARE") >= 5

mm_src = (root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
assert "base->_desc.width < 128u || base->_desc.height < 128u" in mm_src
assert "view->_isCaiDisplayFramebuffer = _isCaiDisplayFramebuffer;" in mm_src
assert "nm-opd-snap35:" in mm_src
assert "if (colorPrivRt && !isSmallColorT63) poolEligible = NO;" in mm_src
assert "rp.render_mode != NM_RENDER_MODE_GMEM && rp.sample_count == 1u && renderArrayLen <= 1u" in mm_src

# 3. Host ASan/UBSan test of OpdPosterBurst029 under OPD_RUNTIME_035 (94000 mC threshold)
with tempfile.TemporaryDirectory() as td:
    wd = Path(td)
    exe = wd / "test-poster-035"
    code = r'''
#include <cassert>
#include "OpdPosterBurst029.h"
int main() {
    OpdPosterBurst029 p{};
    // 88.4 C and 91.9 C (actual live Build 034 PosterBoard decode spikes) must activate Read boost!
    assert(p.update(6u, 16000000ull, true, false, 88400, 998u, false, false, true));
    assert(p.reason == OpdPosterBurst029::Read);
    assert(p.update(12u, 16000000ull, true, false, 91900, 882u, false, false, true));
    assert(p.reason == OpdPosterBurst029::Read);
    // >= 94.0 C must still reject with Thermal!
    assert(!p.update(18u, 16000000ull, true, false, 94000, 900u, false, false, true));
    assert(p.reason == OpdPosterBurst029::Thermal);
    return 0;
}
'''
    sp.run([
        "xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
        "-DOPD_RUNTIME_032=1", "-DOPD_RUNTIME_033=1", "-DOPD_RUNTIME_034=1", "-DOPD_RUNTIME_035=1",
        "-I", str(root / "drivers/opd2404-src"),
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-x", "c++", "-", "-o", str(exe),
    ], input=code, text=True, check=True)
    sp.run([str(exe)], check=True)

print("check-opd2404-035 PASS (AirDrop TQM/ADDBA + Metal Stencil8/VSC/SYSMEM/pool + OpdPosterBurst029 94C)")

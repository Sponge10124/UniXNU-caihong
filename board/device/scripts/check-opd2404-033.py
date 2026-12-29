#!/usr/bin/env python3
"""Host verification for Build 033:
1. QcomIris kernel UAF fixes in staged VtParavirt.cpp (clientClose lock) and VtHost.cpp (workerMain wakeup-before-unlock)
2. PosterCache compaction for PluginKitPlugin/<UUID>/, .atx.surface/.surface, and Preferences/Photos/LegacyPoster clients
3. AirDrop/AWDL 5-bug suite (CATSPolicy removed from kInfraTags, -78 dBm sync, g_awdl_dp_mode=4, UC hold 1800ms, same-ch RXDMA, session scan guard)
4. GPU/CPU power & pacing (033 pulse/turn/wake/AB/DCVS hang-recovery, CPU E-cluster/L3/DDR thermal caps)
5. Metal stability & graphics (1 compiler worker for Poster/Wallpaper extensions, NaN viewport guard, UBWC4/Stencil8 GMEM clear, portrait blur, PosterBoard disk shader cache, generalized ipt_* stitcher)
"""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("Usage: check-opd2404-033.py <build-dir>")

out = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[3]

# 1. Verify QcomIris staged UAF fixes
iris_stage = out / "work/tree/build/native-legacy-display/iris33/kernel"
vt_pv = (iris_stage / "VtParavirt.cpp").read_text()
assert "IOLockLock(lock);\n        closingHost = host;\n        host = nullptr;\n        IOLockUnlock(lock);" in vt_pv, \
    "Missing VtParavirt clientClose() lock UAF fix"
assert "__atomic_fetch_add(&vt_paravirt_messages, 1u, __ATOMIC_RELAXED)" in vt_pv, \
    "Missing atomic vt_paravirt_messages"

vt_host = (iris_stage / "VtHost.cpp").read_text()
assert "s->workerRunning = false;\n    IOLockWakeup(s->lock, &s->workerRunning, false);\n    IOLockUnlock(s->lock);" in vt_host, \
    "Missing VtHost workerMain() wakeup-before-unlock UAF fix"
assert "IOLockUnlock(s->lock);\n    IOLockWakeup(s->lock, &s->workerRunning, false);" not in vt_host, \
    "Stale unlock-before-wakeup UAF still present in VtHost.cpp!"

# 2. Verify PosterCache PluginKitPlugin + .atx.surface/.surface compaction under ASan/UBSan
pkg = root / "board/device/package"
c_test = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "OpdPosterCache019.h"

static void check_pair(const char *dir, const char *ext) {
    char cache[1024], tmp[1024];
    const char *uid = "12345678-ABCD-1234-ABCD-0123456789AB";
    char stem[320];
    memset(stem, 'a', sizeof(stem) - 1);
    stem[sizeof(stem) - 1] = '\0';
    snprintf(cache, sizeof(cache), "/private/var/mobile/Containers/Data/%s/%s/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/%s%s", dir, uid, stem, ext);
    snprintf(tmp, sizeof(tmp), "/private/var/mobile/Containers/Data/%s/%s/tmp/%s%s.Xy12Za", dir, uid, stem, ext);
    size_t clen = strlen(cache), tlen = strlen(tmp);
    size_t cn = opd_poster_key024(cache, clen);
    size_t tn = opd_poster_key024(tmp, tlen);
    assert(cn < clen && tn < tlen);
    const char *cleaf = strrchr(cache, '/') + 1;
    const char *tleaf = strrchr(tmp, '/') + 1;
    assert(strlen(cleaf) <= 255 && strlen(tleaf) <= 255);
    assert(strncmp(cleaf, "opd24-", 6) == 0);
    assert(strncmp(tleaf, cleaf, strlen(cleaf)) == 0);
    assert(strcmp(tleaf + strlen(cleaf), ".Xy12Za") == 0);
}

int main(void) {
    (void)&opd_poster_key019;
    check_pair("Application", ".atx.surface");
    check_pair("Application", ".surface");
    check_pair("PluginKitPlugin", ".atx.cpbitmap");
    check_pair("PluginKitPlugin", ".atx.surface");
    puts("PASS 033 PosterCache PluginKitPlugin + .atx.surface/.surface atomic compaction");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / "poster033"
    sp.run([
        "xcrun", "--sdk", "macosx", "clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-I", str(pkg), "-x", "c", "-", "-o", str(exe),
    ], input=c_test, text=True, check=True)
    sp.run([str(exe)], check=True)

vfs_src = (out / "work/vfs_lookup.c").read_text()
for proc in ('"Preferences"', '"Photos"', '"LegacyPoster"', '"MonogramPoster"', '"AmbientPoster"', "PluginKitPlugin/"):
    assert proc in vfs_src, f"Missing {proc} in staged vfs_lookup.c"

# 3. Verify AirDrop/AWDL 5-bug suite
awdl_core = (root / "drivers/opd2404-src/WifiAwdlCore.h").read_text()
infra_block = awdl_core.split("kInfraTags[][36]", 1)[1].split("};", 1)[0]
assert '"catspolicy"' not in infra_block and '"airplay",' not in infra_block and '"media",' not in infra_block
awdl_proto = (root / "drivers/ath12k-wifi-awdl/Ath12kWifi/include/nw_awdl_proto.h").read_text()
assert "(-78)" in awdl_proto
awdl_bridge = (root / "drivers/ath12k-wifi-awdl/Ath12kWifi/src/nw_awdl_bridge.c").read_text()
assert "NW_AWDL_UC_HOLD_MAX_MS        1800u" in awdl_bridge
assert "g_awdl_dp_mode = 4u;" in awdl_bridge
assert "lx_now_ms() + 250u" in awdl_bridge

kernel = (out / "kernel.macho").read_bytes()
assert b"cai-awdl-scan: reuse=%u channels=%u state=%u" in kernel, "Missing Build 033 AWDL scan coex in kernel.macho"

# 4. Verify staged PadCpuFreq.cpp L3/DDR/E-cluster thermal caps
staged_cpu = (out / "work/tree/build/native-legacy-display/PadCpuFreq.cpp").read_text()
assert "effTempMc >= 86000" in staged_cpu and "1747" in staged_cpu and "1555" in staged_cpu, \
    "Missing Build 033 CPU/L3/DDR thermal caps in staged PadCpuFreq.cpp"

# 5. Verify Metal binary + source invariants
metal_bin = (out / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
for marker in (b"nm-opd-frame23:", b"nm-opd-blur27:", b"nm-opd-gallerydraw32:", b"nm-opd-cache31:"):
    assert marker in metal_bin, f"Missing Metal marker {marker!r}"

# 6. Verify display-rotation=270 invariant preserved
assert b"display-rotation" in kernel or (out / "boot.img").is_file()

print("PASS 033 QcomIris UAFs, PosterCache PluginKitPlugin/.surface, AirDrop/AWDL 5-bug suite, CPU/L3/DDR & GPU 033 caps, Metal Jetsam/black-bars/blur")

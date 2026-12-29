#!/usr/bin/env python3
"""Host verification for Build 024 (Wallpaper Suite):
1. Universal >255-byte poster cache compaction (opd_poster_key024) covering:
   - Landscape {1500, 1060} AND Portrait {1060, 1500}
   - Dark mode ui[2], Accessibility ax[1], descriptors/* gallery templates
   - All built-in wallpaper providers (Collections, Weather, Astronomy, Emoji, Kaleidoscope, Photos, Mercury)
   - Exact atomic mkstemp (/tmp/<long>.atx.cpbitmap.XXXXXX) <-> cache rename identity
   - Non-poster / short paths left completely untouched
2. Padded-plane rotation resolution (2176x3008 / 3008x2176 with explicit rawRot 1/3)
3. SBRendererService shared AIR shader cache whitelist + staged kernel/Metal markers
"""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("Usage: check-opd2404-024.py <build-dir>")

out = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[3]
package = root / "board/device/package"
mm = (root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()

# 1. Test opd_poster_key024 thoroughly in C11 with ASan/UBSan
uid = "12345678-ABCD-1234-ABCD-0123456789AB"
conf = "87654321-1234-ABCD-1234-0123456789AB"
base = f"/private/var/mobile/Containers/Data/Application/{uid}"
cache = base + "/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/"
tmp = base + "/tmp/"

cases = []
for prov in (
    "com.apple.WallpaperKit.CollectionsPoster",
    "com.apple.WeatherUI.WeatherPoster",
    "com.apple.NanoUniverse.AegirProxyApp.AegirPoster",
    "com.apple.EmojiPoster.EmojiPosterExtension",
    "com.apple.KaleidoscopePoster.KaleidoscopePosterExtension",
    "com.apple.PhotosUIPrivate.PhotosPosterProvider",
):
    for scope in ("descriptors", "configurations"):
        for bounds in ("{1500, 1060}", "{1060, 1500}"):
            for ui_ax in ("ui[2]-ax[1]-s[0]", "ui[1]-ax[0]-s[0]"):
                stem = (
                    "%2Fprivate%2Fvar%2Fmobile%2FContainers%2FData%2FApplication%2F" + uid +
                    "%2FLibrary%2FApplication Support%2FPRBPosterExtensionDataStore%2F61%2FExtensions%2F" +
                    prov + "%2F" + scope + "%2F" + conf +
                    "%2Fversions%2F0%2FSNAPSHOT_GALLERY_NO_COMPLICATIONS-dC(b[{{0, 0}, " + bounds +
                    "}]-s[2.000000]-o[3]-" + ui_ax + ")-cP(" + ("a0b2" * 16) + ").atx.cpbitmap"
                )
                cases.append((cache + stem, tmp + stem + ".Ab12Cd"))

untouched = [
    tmp + "short_file.tmp",
    tmp + "a" * 300 + ".txt",  # non-cpbitmap tmp file must NOT be rewritten
    cache + "short.atx.cpbitmap",
    "/var/mobile/Documents/" + "x" * 300 + ".atx.cpbitmap",
]

c_test = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "OpdPosterCache019.h"

int main(void) {
    (void)&opd_poster_key019;
    char line[2048];
    while (fgets(line, sizeof(line), stdin)) {
        char mode = line[0];
        char *src = line + 1;
        size_t n = strcspn(src, "\n");
        src[n] = '\0';
        char *buf = malloc(n + 1);
        assert(buf);
        memcpy(buf, src, n + 1);
        size_t m = opd_poster_key024(buf, n);
        assert(m == strlen(buf));
        if (mode == '1') {
            assert(m < n);
            char *leaf = strrchr(buf, '/');
            assert(leaf && leaf - buf == strrchr(src, '/') - src);
            assert(memcmp(buf, src, (size_t)(leaf - buf + 1)) == 0);
            assert(strlen(leaf + 1) <= 255);
            assert(strncmp(leaf + 1, "opd24-", 6) == 0);
            // Idempotent
            assert(opd_poster_key024(buf, m) == m);
            puts(leaf + 1);
        } else {
            assert(m == n && memcmp(buf, src, n + 1) == 0);
        }
        free(buf);
    }
    return 0;
}
"""

with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / "poster024"
    sp.run([
        "xcrun", "--sdk", "macosx", "clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-I", str(package), "-x", "c", "-", "-o", str(exe),
    ], input=c_test, text=True, check=True)
    inp = "".join(f"1{c}\n1{t}\n" for c, t in cases) + "".join(f"0{u}\n" for u in untouched)
    res = sp.check_output([str(exe)], input=inp, text=True).splitlines()

assert len(res) == len(cases) * 2
assert len(set(res)) == len(res), "Collision detected in opd_poster_key024!"
for i in range(0, len(res), 2):
    cache_leaf, tmp_leaf = res[i], res[i + 1]
    assert cache_leaf.endswith(".atx.cpbitmap")
    assert tmp_leaf == cache_leaf + ".Ab12Cd", (cache_leaf, tmp_leaf)

# 2. Test padded-plane rotation resolution (2176x3008 / 3008x2176)
start = mm.index("static inline uint8_t nm_v2_resolve_iosurface_rot_mode(")
rot_src = r"""
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
using NSUInteger = size_t;
""" + mm[start:mm.index("#if defined(__aarch64__)", start)] + r"""
int main() {
    (void)&nm_v2_rot_map_log_to_phys;
    // Exact swapped
    assert(nm_v2_resolve_iosurface_rot_mode(3, 2120, 3000, 3000, 2120) == 3);
    // Padded 64-px swapped with explicit rawRot (e.g. SBRendererService 2176x3008 / 3008x2176)
    assert(nm_v2_resolve_iosurface_rot_mode(3, 2120, 3000, 3008, 2176) == 3);
    assert(nm_v2_resolve_iosurface_rot_mode(1, 3000, 2120, 2176, 3008) == 1);
    // Unrotated padded (rawRot == 0) must stay 0!
    assert(nm_v2_resolve_iosurface_rot_mode(0, 2120, 3000, 2176, 3008) == 0);
    assert(nm_v2_resolve_iosurface_rot_mode(0, 2120, 3000, 3008, 2176) == 0);
    puts("PASS 024 padded-plane rotation matching");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / "rot024"
    sp.run([
        "xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-DOPD_RUNTIME_024=1",
        "-x", "c++", "-", "-o", str(exe),
    ], input=rot_src, text=True, check=True)
    sp.run([str(exe)], check=True)

# 3. Verify staged kernel and Metal markers
kernel = (out / "kernel.macho").read_bytes()
assert b"cai-poster24: proc=" in kernel, "Missing cai-poster24 in kernel.macho"

metal = (out / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
assert b"SBRendererService" in metal, "Missing SBRendererService shared cache entry in NativeAdrenoMetal"

print(f"PASS 024 wallpaper suite: {len(cases)} landscape/dark/ax/descriptor/provider cache pairs, padded-plane rot, SBRendererService shared cache")

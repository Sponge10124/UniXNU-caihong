#!/usr/bin/env python3
"""Check the OPD2404 poster producer paths and 012 launch registration policy."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions and optionally one build directory")
root = Path(__file__).resolve().parents[3]
metal = root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
with tempfile.TemporaryDirectory() as tmp:
    binary = Path(tmp) / "poster"
    sp.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-Wall", "-Wextra",
            "-Werror", "-I", metal, "-x", "c++", "-", "-o", binary], text=True, check=True, input=r"""
#include "OpdFrameState.h"
#include <cassert>
int main() {
    // 011's 45 sampled full-screen slow frames. Event flags are not in
    // the trace. Check all combinations instead of assuming eligibility.
    assert(opdPosterReject(1,1,false,false,false,true,false,false)==192);
    for (unsigned i=0; i<45; ++i) {
        const unsigned draws = i<42 ? 3 : 15;
        for (unsigned flags=0; flags<16; ++flags) {
            for (int horizontal=0;horizontal<2;++horizontal) {
                assert(opdPosterThrottle(horizontal?3000:2120, horizontal?2120:3000,
                    2,draws,flags&1,flags&2,flags&4,flags&8) == (flags==0));
            }
        }
    }
    assert(!opdPosterThrottle(2120,3000,1,3,0,0,0,0));
    assert(!opdPosterThrottle(2120,3000,3,3,0,0,0,0));
    assert(!opdPosterThrottle(2120,2999,2,3,0,0,0,0));
    assert(!opdPosterThrottle(2120,3000,2,0,0,0,0,0));
    assert(!opdPosterThrottle(2120,3000,2,17,0,0,0,0));
    assert(opdPosterThrottle(2120,3000,2,16,0,0,0,0));
}
""")
    sp.run([binary],check=True)
print("PASS 012 poster frame classes, both orientations, event exclusions and memoryless guard")
if len(sys.argv)==2:
    work = Path(sys.argv[1]).resolve() / "work"
    metal_bin = work / "metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-poster: admission=" in metal_bin.read_bytes()
    kexec = (work / "kern_exec.o").read_bytes()
    assert b"com.apple.LaunchServices-" in kexec and b"cai-ls: clean 22G100 cache retained" not in kexec
    iris = work / "tree/build/native-legacy-display/iris33"
    marker = b"_opd_iris_root_progress"
    assert marker in sp.check_output(["nm", "-u", iris / "IrisMmu.o"])
    assert marker in sp.check_output(["nm", "-gU", iris / "PadIrisVideoProbe.o"])
    print("PASS 012 Metal pacing marker, LaunchServices rebuild and Iris prepare checkpoints")

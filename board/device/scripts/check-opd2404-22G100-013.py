#!/usr/bin/env python3
"""Offline OPD2404 checks for the color heap policy and the live Iris provider."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions and optionally one build directory")
root = Path(__file__).resolve().parents[3]
metal = root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
with tempfile.TemporaryDirectory() as tmp:
    binary = Path(tmp) / "heap"
    sp.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-Wall", "-Wextra",
            "-Werror", "-I", metal, "-x", "c++", "-", "-o", binary], text=True, check=True, input=r"""
#include "OpdFrameState.h"
#include <cassert>
int main() {
    const char *values[] = {nullptr,"","0","1","other"};
    for (int opt=0;opt<5;opt++)
        for (int heap=0;heap<5;heap++)
            for (int all=0;all<5;all++)
                assert(opdHeapColorCompression(values[opt],values[heap],values[all])
                       == (opt==3 && heap<3 && all<3));
}
""")
    sp.run([binary],check=True)
source = (metal / "NativeAdrenoMetalV2.mm").read_text()
assert source.count("nm_v2_heap_color_layout_for_desc(desc, fmt, sampleCount, mips, is3D, slices, chipId)") == 2
print("PASS 013 heap color policy, 125 override combinations and shared allocation/size selector")
if len(sys.argv)==2:
    work = Path(sys.argv[1]).resolve() / "work"
    iris = work / "tree/build/native-legacy-display/iris33"
    probe = (iris / "PadIrisVideoProbe.cpp").read_text()
    for s in ["state.visibility = {&state.tables, publishTable}", "bindVideoOps(v);",
              "&v.memory, &v.tables.provider, &v.visibility", "&v.core, &v.ops, &v.vpuIo",
              "progress(2641)", "progress(2642)"]:
        assert s in probe, s
    assert probe.index("bindVideoOps(v);") < probe.index("qcom_iris_mmu_prepare(")
    # Verify that the arm64e build materialized all four sets of callbacks
    # during driver startup, as it does for the working table provider.
    relocs = sp.check_output(["xcrun","otool","-rv",iris/"PadIrisVideoProbe.o"],text=True)
    for symbol in ("publishTable","hostAllocate","hostRelease","kitRead64","kitWrite64",
                   "smmuWrite","powerOnController","scheduleRecovery"):
        assert any("PAGE21" in line and symbol in line for line in relocs.splitlines()),symbol
    bundle = (work / "metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    assert b"nm-opd-heap: tiled=" in bundle and b"nm-opd-poster: admission=" in bundle
    print("PASS 013 live Iris bindings and both Metal diagnostics")

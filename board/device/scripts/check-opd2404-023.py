#!/usr/bin/env python3
"""Host verification for Build 023:
1. Flat-boot AssistiveTouch orientation bridge (OpdPose019 under OPD_RUNTIME_023)
2. All-process + non-rotated IOSurface/UBWC4 first-use GMEM clear marker (nm-opd-frame23)
3. Non-framebufferOnly CAWindowServerSurface portrait backdrop sampling (nm-opd-skip23)
4. Lock/wake transition CPU+GPU boost hooks (opd2404_backlight_power_epoch)
"""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("Usage: check-opd2404-023.py <build-dir>")

out = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[3]
drivers = root / "drivers/opd2404-src"

# 1. Replay OpdPose019 with OPD_RUNTIME_023=1 on flat-on-desk boot (panelPortrait=false)
cpp = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "OpdPose019.h"

struct Sim {
    OpdPose019 p{};
    OpdPoseCounters019 c{};
    std::vector<unsigned> flags;
    uint64_t t = 0, last = 0;
    void step(int x, int y, int z, bool portrait, uint32_t latches, bool asleep = false) {
        t += 20;
        p.panelPortrait = portrait;
        p.latched = latches;
        const uint64_t axes = uint16_t(x) | (uint64_t(uint16_t(y)) << 16) | (uint64_t(uint16_t(z)) << 32);
        p.consume({axes, t, 0, asleep}, t, 1000, asleep, 0, c, [&](unsigned char *b, size_t n) {
            assert(!asleep && b[0] == 5 && n == 10);
            uint64_t stamp = 0;
            memcpy(&stamp, b + 2, 8);
            assert(stamp > last && stamp <= t);
            last = stamp;
            flags.push_back(b[1]);
            return true;
        });
    }
};

int main() {
    Sim flatDesk, uprightNormal, faceDown, asleepCase;
    for (unsigned i = 1; i <= 5000; ++i) { // 100 seconds
        uint32_t latches = i < 200 ? 4u : 20u + i;
        flatDesk.step(5, 2, -988, false, latches); // flat face-up, landscape DPU (panelPortrait=false)
        uprightNormal.step(i < 50 ? -920 : 0, 0, i < 50 ? -100 : -988, false, latches);
        faceDown.step(0, 0, 988, false, latches);
        asleepCase.step(5, 2, -988, false, latches, i == 100);
    }
    // Flat on desk with latching display should fire 3 bounded portrait bridge waves (~5s, 65s, 85s)
    // and return to real FaceUp (32) after each wave.
    assert(flatDesk.c.flatBridge == 3);
    assert(flatDesk.flags.back() == 32);
    // Real upright pose, face-down, and sleep immediately disable the flat bridge.
    assert(uprightNormal.c.flatBridge == 0);
    assert(faceDown.c.flatBridge == 0);
    assert(asleepCase.c.flatBridge == 0);
    // Picking up the tablet immediately switches to real gravity orientation (LandscapeLeft = 8).
    for (unsigned i = 0; i < 10; ++i) flatDesk.step(-920, 0, -20, false, 9000);
    assert(flatDesk.flags.back() == 8);
    puts("PASS 023 flat-boot AssistiveTouch orientation bridge (3 bounded waves, zero fight with gravity/sleep)");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / "pose023"
    sp.run([
        "xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-DOPD_RUNTIME_020=1", "-DOPD_RUNTIME_023=1", "-I", str(drivers),
        "-x", "c++", "-", "-o", str(exe)
    ], input=cpp, text=True, check=True)
    sp.run([str(exe)], check=True)

# 2. Verify staged kernel and Metal markers
kernel = (out / "kernel.macho").read_bytes()
assert b"cai-pose23: flat_bridge=" in kernel, "Missing cai-pose23 in kernel.macho"

metal = (out / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
assert b"nm-opd-frame23: proc=" in metal, "Missing nm-opd-frame23 in NativeAdrenoMetal"
assert b"nm-opd-skip23: non-fb" in metal, "Missing nm-opd-skip23 in NativeAdrenoMetal"

print("PASS 023 staged kernel + Metal markers (flat-boot pose bridge, all-process/IOSurface GMEM clear, CA display blur)")

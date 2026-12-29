#!/usr/bin/env python3
"""Replay OPD2404 interaction demand, wake notification and compositor read slots."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Use assertions and an optional build directory")
scripts = Path(__file__).resolve().parent
root = scripts.parents[2]
metal = root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
kit = scripts.parent / "package/board473"
cpp = (root / "drivers/opd2404-src/CaihongGpuProbe.cpp").read_text()
support = (scripts / "build-opd2404-22G100-board.py").read_text()
probe = cpp[cpp.index("static constexpr unsigned padTopLevel"):cpp.index("static uint32_t padDcvsState")]
wake = support[support.index('extern "C" void opd2404_gop_set_asleep(bool asleep) {'):
               support.index('extern "C" bool opd2404_gop_asleep(void) {')]
assert wake.strip().endswith("}")
harness = r"""
#include <cstdint>
#include <cassert>
#include <thread>
#include "PadA750DcvsSource.h"
#include "OpdReadSlots018.h"
int opd2404_panel_active_hz;
unsigned native_touch_contacts;
static uint64_t now = 1000000000;
uint64_t mach_absolute_time() { return now; }
void absolutetime_to_nanoseconds(uint64_t dt, uint64_t *ns) { *ns=dt; }
static bool logicalDisplayAsleep;
static unsigned wakes;
static void (*cai_display_demand)() = []{++wakes;};
""" + probe + wake + r"""
int main() {
    static_assert(padTopLevel==11 && padGpuMHz[11]==834);
    for (int hz : {120,144}) {
        opd2404_panel_active_hz=hz;
        native_touch_contacts=1;
        caiCost={};
        CaiGpuDemand d{};
        auto level=[&](unsigned misses=0,unsigned cap=11,bool allowed=true,uint64_t age=0){
            return d.update(allowed,false,false,0,misses,now,age,cap);
        };
        assert(level()==10);
        caiGpuJobCost(31,1,200001,1,true);
        caiGpuJobCost(31,1,200001,0,false);
        assert(level()==10);
        caiGpuJobCost(31,1,200001,0,true);
        assert(level()==11);
        const auto start=now;
        now+=6000000;
        assert(level()==11 && caiCost.held==1);
        now=start+2000000000ull/hz;
        assert(level()==11);
        ++now;
        assert(level()==10);
        assert(level(1)==11);
        assert(level(0,10)==0 && !d.pressureAt);
        assert(level()==10);
        assert(level(1)==11);
        assert(level(0,11,false)==0 && !d.pressureAt);
        assert(level(1)==11);
        assert(level(0,11,true,16000001)==0 && !d.pressureAt);
        native_touch_contacts=0;
        now+=20000000;
        assert(level(1)==11);
        now+=6000000;
        assert(level()==11);
        now+=650000000;
        assert(level()==0);
        native_touch_contacts=1;
        opd2404_panel_active_hz=60;
        assert(level(1)==0);
    }
    for (unsigned i=0;i<512;++i) {
        opd2404_gop_set_asleep(false);
        opd2404_gop_set_asleep(true);
        opd2404_gop_set_asleep(true);
        assert(wakes==i && logicalDisplayAsleep);
        opd2404_gop_set_asleep(false);
        assert(wakes==i+1 && !logicalDisplayAsleep);
    }
    OpdReadSlots018 slots;
    assert(slots.acquire() && slots.acquire() && !slots.acquire());
    assert(slots.pending==2 && slots.overlaps==1 && slots.full==1);
    slots.release();
    slots.release();
    std::thread workers[4];
    for (auto& t : workers) t=std::thread([&]{
        for (int i=0;i<10000;++i) if (slots.acquire()) {
            const auto n=slots.pending.load();
            assert(n==1 || n==2);
            slots.release();
        }
    });
    for (auto& t : workers) t.join();
    assert(!slots.pending.load());
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "schedule"
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O1","-DOPD_RUNTIME_016=1","-DOPD_RUNTIME_018=1",
            "-fsanitize=undefined","-fno-sanitize-recover=all","-I",metal,"-I",kit,
            "-o",exe,"-x","c++","-"],input=harness,text=True,check=True)
    sp.run([exe],check=True)
print("PASS 018 demand at 120/144 Hz, cap and idle exits, 512 wake transitions, two read slots")
if len(sys.argv)==2:
    out = Path(sys.argv[1])
    assert b"cai-demand18:" in (out/"kernel.macho").read_bytes()
    assert b"nm-opd-reads18:" in (out/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    print("PASS 018 demand and read-retire markers in staged kernel and Metal")

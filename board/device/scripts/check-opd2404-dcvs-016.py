#!/usr/bin/env python3
"""Replay the actual OPD2404 governor with synthetic counters and GMU replies."""
from pathlib import Path
import mmap
import re
import struct
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and an optional staged build directory")
scripts = Path(__file__).resolve().parent
package = scripts.parent / "package"
source = scripts.parents[2] / "drivers/opd2404-src/CaihongGpuProbe.cpp"
cpp = source.read_text()
kit = package / "board473"
if len(sys.argv) == 2:
    out = Path(sys.argv[1]).resolve()
    tree = out / "work/tree"
    kit = tree / "kits/sheng/board473"
    probe = tree / "build/native-legacy-display/CaihongGpuProbe.o"
    assert b"cai-bw: state=" in probe.read_bytes()
    info = sp.check_output(["dwarfdump", "--debug-info", probe], text=True)
    table = info.split('("padGpuMHz")', 1)[1]
    header = Path(re.search(r'DW_AT_decl_file\s+\("([^"]+)"\)', table)[1])
    assert header.samefile(kit / "PadA750DcvsSource.h")
    assert '("wholeBeatsPerUs")' not in info and '("bucket")' in info
    with (out / "payload.img").open("rb") as fp, mmap.mmap(fp.fileno(), 0, access=mmap.ACCESS_READ) as data:
        for key in (b"opd2404-gpu-stock-dvfs", b"opd2404-gpu-average-bw"):
            values = [struct.unpack_from("<II", data, match.end())
                      for match in re.finditer(key.ljust(32, b"\0"), data)]
            assert values == [(4, 1)], (key, values)
    print("PASS 016 staged GPU object, board clock table and both ADT feature requests")

def section(first, stop):
    start = cpp.index(first)
    return cpp[start:cpp.index(stop, start)]

votes = (package / "ShengGmuVotes.c").read_text()
table = (kit / "ShengGmuVotesSource.h").read_text()
host = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "PadA750DcvsSource.h"
static int opd2404_panel_active_hz;
static unsigned native_touch_contacts;
static uint64_t now;
static uint64_t mach_absolute_time() { return now; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns=t; }
static unsigned regs[0x4000];
static bool caiGxReadable() {return true;}
static int ringRead(void *,unsigned r,uint32_t *v) {*v=regs[r];return 0;}
static int ringWrite(void *,unsigned r,uint32_t v) {regs[r]=v;return 0;}
static int ringBarrier(void *) {return 0;}
static uint32_t padBusMeasuredMBps, padBusAppliedMBps, padBusWindows, padBusRejected;
static uint32_t padGpuAverageBwState, padGpuAverageBwVotes, padBusVoteFailures, padDcvsPeakMHz;
static uint32_t native_gpu_dcvs[4], lastVote, messages;
static int reply;
static int caiHfiVote(unsigned id, const uint32_t *data, unsigned count) {
    assert(id==30 && count==3 && data[0]==1);
    lastVote=data[2];
    ++messages;
    int rc=reply;
    reply=0;
    return rc;
}
""" + table[:table.index("static const AdrenoHfiBcm")] + votes[votes.index("unsigned ShengGmuPerfVote("):] + """
static unsigned caiStockLevels=SHENG_GPU_OPPS;
""" + section("static constexpr unsigned padTopLevel", "static uint32_t padDcvsState") + section(
    "static constexpr unsigned padDdrLevels", "static bool caiHfiFailed") + section(
    "static bool padGpuVote(", "static void padGovernA750(") + r"""
static void gesture(int hz) {
    opd2404_panel_active_hz=hz;
    caiCost={};
    now=2000000000;
    native_touch_contacts=1;
    CaiGpuDemand d{};
    auto floor=[&](bool hint=false,unsigned miss=0,uint64_t age=8000000){
        return d.update(true,false,hint,1,miss,now,age,padTopLevel);
    };
    assert(floor()==10 && floor(true)==11);
    native_touch_contacts=0;
    now+=50000000;
    assert(floor()==9 && floor(true)==10);
    const unsigned pressured=OPD_RUNTIME_016?11:10;
    assert(floor(false,1)==pressured);
    assert(floor()==9);
    caiGpuJobCost(31,1,100000,0,true);
    assert(floor()==9);
    caiGpuJobCost(31,1,100001,0,true);
    assert(floor()==pressured && floor()==9);
    caiGpuJobCost(31,1,960001,1,true);
    caiGpuJobCost(31,1,960001,0,false);
    assert(floor()==9);
    caiGpuJobCost(31,1,960001,0,true);
    assert(floor()==pressured && caiCost.late==1);
#if OPD_RUNTIME_016
    assert(caiCost.twice==1 && caiCost.four==1);
#endif
    assert(!d.update(false,true,true,1,1,now,0,11));
    assert(!d.update(true,true,true,1,1,now,0,10));
    assert(!d.update(true,false,false,0,1,now,16000001,11));
    assert(!floor(true,1,100000001));
    now=caiTouchLastAbs+650000000;
    assert(floor(false,1,100000000)==pressured);
    ++now;
    assert(!floor(true,1));
    opd2404_panel_active_hz=60;
    native_touch_contacts=1;
    assert(!floor(true,1));
}
int main(){
    static_assert(padTopLevel==11 && padGpuMHz[11]==834 && padGpuMHz[10]==770 && padGpuMHz[9]==720);
    static_assert(padFullDdrKbps==66000000);
    assert(sheng_gmu_opps[SHENG_GMU_OPPS-1].hz>0);
    for (unsigned i=0; i<=padTopLevel; ++i) assert(sheng_gpu_opps[i].hz==padGpuMHz[i]*1000000ull);
    for (unsigned i=0; i<padDdrLevels; ++i) assert(padGpuDdrKbps[i]==sheng_gpu_bandwidths[i]);
    gesture(120);
    gesture(144);
    PadGpuBusMeter meter{};
    assert(meter.prepare());
    uint64_t t=1;
    const auto base=meter.low0;
    for(unsigned i=0; i<4; ++i) regs[base+i]=0xfffffff0;
    assert(meter.sample(t,true) && !meter.valid);
    assert(meter.sample(t+13000000,true) && !meter.valid);
    auto advance=[&](uint64_t elapsed,unsigned beats) {
        t+=elapsed;
        for(unsigned i=0; i<4; ++i) regs[base+i]+=beats/4+(i<beats%4);
        assert(meter.sample(t,true));
    };
    advance(20000000,10000000);
    const unsigned expected=OPD_RUNTIME_016?16000:15300;
    assert(meter.valid && meter.mbps==expected && padBusMeasuredMBps==expected);
    padGpuAverageBwState=2;
    assert(padGpuVote(11,meter.mbps));
    assert(padBusAppliedMBps==expected && (lastVote>>16)==expected*65536ull/66000);
    advance(20000000,10000001);
    assert(meter.valid && meter.mbps==(OPD_RUNTIME_016?16050:15300));
    advance(20000000,41250000);
    assert(meter.valid && meter.mbps==(OPD_RUNTIME_016?66000:62950));
    if(OPD_RUNTIME_016) assert(padGpuVote(11,meter.mbps) && (lastVote>>16)==0xfffe);
    advance(20000000,42000000);
    assert(!meter.valid);
    advance(200000001,20);
    assert(!meter.valid && padBusRejected==2);
    advance(20000000,0);
    assert(meter.valid && meter.mbps==0 && padGpuVote(11,0));
    assert(padBusAppliedMBps==3599);
    const unsigned before=messages;
    reply=-6;
    assert(padGpuVote(11,expected) && messages==before+2 && padGpuAverageBwState==3 && lastVote==8);
    padGpuAverageBwState=2;
    reply=-8;
    assert(!padGpuVote(11,expected) && messages==before+3);
    meter.release();
    printf("PASS %s demand, inertia bounds, frequency table, GBIF windows, GMU votes and rejection\n",
           OPD_RUNTIME_016?"016":"015");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / "dcvs.cpp").write_text(host)
    for enabled in (0, 1):
        sp.run(["xcrun","--sdk","macosx","clang++","-std=c++17","-Wall","-Wextra","-Werror",
                "-Oz","-fsanitize=address,undefined","-fno-sanitize-recover=all",
                "-I",kit,f"-DOPD_RUNTIME_016={enabled}","dcvs.cpp","-o","dcvs"],cwd=path,check=True)
        sp.run([path/"dcvs"],check=True)

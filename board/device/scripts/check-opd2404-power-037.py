#!/usr/bin/env python3
"""Exercise the staged CPU DDR decision, using no device or MMIO."""
from pathlib import Path
import subprocess
import sys
import tempfile

from opd2404_power037 import stage_power037

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit('Use python3 -B check-opd2404-power-037.py [build-dir]')
root = Path(__file__).resolve().parents[3]
drivers = root / 'drivers/opd2404-src'
subdir = Path('work/tree/build/native-legacy-display')
out = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else None
source = None
if out:
    board = out / subdir
    source = (board / 'PadCpuFreq.cpp').read_text()
    for header in ('OpdPower036.h', 'OpdPower037.h'):
        assert (board / header).read_bytes() == (drivers / header).read_bytes(), header
    for artifact in (out / 'kernel.macho', board / 'PadCpuFreq.o'):
        assert b'cai-ddr37: win=' in artifact.read_bytes(), artifact
else:
    for prior in sorted((root / 'build').glob('rebuild-036-*'), reverse=True):
        path = prior / subdir / 'PadCpuFreq.cpp'
        if path.is_file():
            source = stage_power037(path.read_text())
            break
if source is None:
    raise SystemExit('Need staged 036 CPU source or supply a 037 build directory')
try:
    stage_power037(source)
except ValueError:
    pass
else:
    raise AssertionError('duplicate staging accepted')

assert source.count('opdDown036(') == 3
assert source.count('ddr037.lower(') == 1
start = source.index('                if (wantDdr >= gDdr.curLevel) ddr037.clear')
end = source.index('\n            }\n        }\n\n        if (&opd2404_cpu_idle_nudge_wfi_cores)', start)
policy = source[start:end]
assert policy.count('sendCpuDdrVote(wantDdr)') == 2

cpp = r"""
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "OpdPower036.h"
#include "OpdPower037.h"
struct Replay {
    struct { unsigned curLevel=5; } gDdr;
    OpdDdr037 ddr037;
    unsigned downDdr=0, writes=0;
    bool dispAsleep=false,resumed=false,coldBoot=false,activeGaming=false,uiDeadlineBoost=false;
    bool touchDelta=false,blTransition=false,posterRotated=false,posterActive=false,framing=false;
    unsigned displayLatchHz=0,latchDelta=0,submitDelta=0,beforeMissDelta=0,untilMissDelta=0;
    bool fastPoll=false;
    unsigned long long ns=16000000;
    unsigned gpuBusyPct=0,maxPBusy=400,peak=410,busy[1]={400},ewmaBusy[1]={400};
    int maxCpuTempMc=65000;
    void sendCpuDdrVote(unsigned level) { ++writes; gDdr.curLevel=level; }
    void baseline(unsigned target) {
        if(target>=gDdr.curLevel) {
            downDdr=0;
            if(target>gDdr.curLevel) sendCpuDdrVote(target);
        } else if(opdDown036(downDdr,fastPoll?16:8,dispAsleep&&gDdr.curLevel>3)) {
            sendCpuDdrVote(target);
        }
    }
    void step(unsigned wantDdr) {
""" + policy + r"""
    }
};
static Replay beforeDip() {
    Replay r;
    for (int i=0;i<7;++i) r.step(4);
    assert(!r.writes && r.downDdr==7);
    return r;
}
int main() {
    for (unsigned target=0;target<=9;target++) {
        Replay r=beforeDip();
        r.step(3);
        assert(!r.writes && r.ddr037.pending);
        r.step(target);
        assert(!r.ddr037.pending && r.gDdr.curLevel==target);
        assert(r.writes==(target!=5) && r.ddr037.rebound==(target>3));
        assert(!r.downDdr);
    }
    Replay a, b;
    for (unsigned n: {4u,4u,4u,4u,4u,4u,4u,3u,4u}) {
        a.baseline(n);
        b.step(n);
    }
    assert(a.writes==2 && b.writes==1 && a.gDdr.curLevel==b.gDdr.curLevel);
    assert(b.ddr037.eligible==1 && b.ddr037.deferred==1 && b.ddr037.rebound==1);
    Replay stable=beforeDip();
    stable.step(4);
    assert(stable.writes==1 && stable.gDdr.curLevel==4 && !stable.ddr037.deferred);
    // Nonquiet inputs must exactly preserve the original timing even at the deadline.
#define CHECK_GATE(change) do { \
    Replay r=beforeDip(); r.change; Replay old=r; \
    r.step(3); old.baseline(3); \
    assert(!r.ddr037.pending && r.gDdr.curLevel==old.gDdr.curLevel); \
    assert(r.writes==old.writes && r.downDdr==old.downDdr); \
} while(false)
    CHECK_GATE(dispAsleep=true); CHECK_GATE(resumed=true); CHECK_GATE(coldBoot=true);
    CHECK_GATE(activeGaming=true); CHECK_GATE(uiDeadlineBoost=true); CHECK_GATE(touchDelta=true);
    CHECK_GATE(blTransition=true); CHECK_GATE(posterRotated=true); CHECK_GATE(posterActive=true);
    CHECK_GATE(framing=true); CHECK_GATE(displayLatchHz=1); CHECK_GATE(latchDelta=1);
    CHECK_GATE(submitDelta=1); CHECK_GATE(beforeMissDelta=1); CHECK_GATE(untilMissDelta=1);
    CHECK_GATE(fastPoll=true); CHECK_GATE(ns=0); CHECK_GATE(ns=20000001); CHECK_GATE(gpuBusyPct=5);
    CHECK_GATE(maxCpuTempMc=0); CHECK_GATE(maxCpuTempMc=80000); CHECK_GATE(maxPBusy=500);
    CHECK_GATE(peak=650); CHECK_GATE(busy[0]=650); CHECK_GATE(ewmaBusy[0]=650);
    CHECK_GATE(gDdr.curLevel=6);
    Replay sleep=beforeDip(); sleep.step(3);
    sleep.dispAsleep=true; sleep.step(2);
    assert(sleep.gDdr.curLevel==2 && !sleep.ddr037.pending);
    Replay touch=beforeDip(); touch.step(3); touch.touchDelta=true; touch.step(9);
    assert(touch.gDdr.curLevel==9 && !touch.ddr037.pending);
    for (unsigned cur=2;cur<10;cur++) for (unsigned plateau=1;plateau<cur;plateau++) {
        for (unsigned next=0;next<=9;next++) {
            Replay r; r.gDdr.curLevel=cur;
            for (unsigned i=0;i<7;i++) r.step(plateau);
            r.step(next);
            bool delayed=cur<=5 && next>=2 && plateau==next+1;
            assert(r.ddr037.pending==delayed && r.gDdr.curLevel==(delayed?cur:next));
            r.step(next);
            assert(!r.ddr037.pending && r.gDdr.curLevel==next);
        }
    }
    puts("PASS 037 DDR staged policy: 2 to 1 simulated writes on dip/rebound, stable descent, immediate rises, exits and caps");
}
"""
with tempfile.TemporaryDirectory(prefix='opd-ddr037-') as tmp:
    exe = Path(tmp) / 'test'
    subprocess.run(['xcrun', '--sdk', 'macosx', 'clang++', '-std=c++17', '-O1', '-Wall',
                    '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', drivers, '-x', 'c++', '-', '-o', exe], input=cpp, text=True, check=True)
    subprocess.run([exe], check=True)
if out:
    print('PASS 037 deployed CPU header, object and kernel telemetry')

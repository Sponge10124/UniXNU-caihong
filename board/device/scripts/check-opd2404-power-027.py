#!/usr/bin/env python3
"""Replay the GPU decision block from the governor, with and without the 027 gate."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit('usage: check-opd2404-power-027.py [build-directory]')
src = Path(__file__).resolve().parents[3] / 'drivers/opd2404-src'
probe = (src/'CaihongGpuProbe.cpp').read_text()
body = probe[probe.index('        const unsigned instantPct ='):probe.index('        const unsigned interactiveFloor=')]
test = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "OpdCadence027.h"
#include "OpdUiCadence.h"
struct Model {
    unsigned padTopLevel=11, ceiling=11, level=10, temperature=460;
    uint64_t ns=10000000, sumNs=70000000, now=0, uiAnimHoldAbs=350000000, quiet=0;
    uint64_t uiAnimHoldUntil=0, ageNs=0, swapAgeNs=0, stepCooldownNs=0, fullBusyNs=0;
    unsigned avgPct=0, percent=0, sumLatches=0, sumFenceMiss=0, sumOver8=0;
    unsigned padDisplayBoosts=0, fenceMissDelta=0, beforeMissDelta=0, over8Delta=0;
    int opd2404_panel_active_hz=120, native_touch_contacts=0;
    bool extended=true, observed=true, cooling=false, gpuTouchDelta=false, submitWake=false;
    bool gpuBlTransition=false, asleepAtWait=false, displayAwake=true;
    struct { bool active=false; } demand;
    struct { unsigned quietSamples=0, quietMisses=0; } caiCost;
    OpdQuiet027 lowRate;
    void tick(){
        now+=ns;
        stepCooldownNs+=ns;
""" + body + r"""
        level=target;
    }
};
int main(){
    // 20 updates/s, ~0.25 ms of GPU work per update. Deliberately inject
    // a fence miss per update to stress the hold path independently of load.
    Model m;
    for (int i=0;i<200;++i) {
        m.sumLatches=(i%5<2)?2:1;
        m.sumFenceMiss=m.sumLatches;
        m.fenceMissDelta=m.submitWake=(i%5==0);
        m.ageNs=m.swapAgeNs=(i%5)*m.ns;
        m.percent=m.submitWake?3:0;
        m.tick();
    }
#if OPD_RUNTIME_027
    assert(m.level==1 && m.caiCost.quietMisses>30);
#else
    assert(m.level>=10);
#endif
    std::printf("control=%d desktop row=%u filtered=%u\n", !OPD_RUNTIME_027,m.level,m.caiCost.quietMisses);
    m.gpuTouchDelta=true; m.tick(); assert(m.level>=8);
    m.gpuTouchDelta=false; m.sumLatches=7; m.avgPct=12; m.fenceMissDelta=1; m.tick();
    assert(m.level==11);
    m.cooling=true; m.tick(); assert(m.level==1);
    for (int why=0;why<9;why++){
        OpdQuiet027 quiet;
        for (int i=0;i<11;i++)
            assert(!quiet.update(true,10000000,70000000,2,2,4,false,false));
        assert(quiet.update(true,10000000,70000000,2,2,4,false,false));
        assert(!quiet.update(why!=0, why==1?400000000:(why==2?0:10000000),
                            why==3?32000000:70000000, why==4?3:2, why==5?6:2,
                            why==6?32:4, why==7, why==8));
        assert(!quiet.elapsed);
    }
    for (unsigned hz: {19u,20u,24u}) {
        for (int i=0; i<120; ++i) {
            bool renew=opdWatch027(false,false,i%6==0,hz,1);
            assert(!renew && opdPollMs(false,false,renew)==16);
        }
    }
    assert(opdWatch027(true,false,0,0,0) && opdWatch027(false,true,0,0,0));
    assert(opdWatch027(false,false,2,0,0) && opdWatch027(false,false,1,60,0));
    assert(opdWatch027(false,false,1,0,3));
    OpdPosterBurst027 poster;
    unsigned reads=16, ticks=0;
    for (int i=0; i<600; ++i) {
        // Once the 3s cap is hit, lookups cannot rearm during cooldown.
        if (i>=300) ++reads;
        ticks+=poster.update(reads,10000000,true,false,55000,220);
    }
    assert(ticks==300);
    assert(!poster.update(reads,10000000,true,false,55000,220));
    assert(poster.update(++reads,10000000,true,false,55000,220));
    assert(!poster.update(reads,10000000,true,false,55000,0));
    assert(!poster.update(++reads,10000000,true,false,80000,300));
    assert(!poster.update(++reads,10000000,true,false,0,300));
    assert(!poster.update(++reads,10000000,false,false,50000,300));
    assert(!poster.update(++reads,10000000,true,true,50000,300));
    assert(!poster.update(reads,10000000,true,false,50000,300));
    poster.previous=UINT32_MAX;
    assert(poster.update(0,10000000,true,false,50000,300));
    assert(poster.remaining==240000000);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'replay'
    for flag in (0,1):
        subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-include','initializer_list',f'-DOPD_RUNTIME_027={flag}',
                        '-I',src,'-x','c++','-','-o',exe],input=test, text=True,check=True)
        subprocess.run([exe],check=True)
print('PASS 027 20 Hz desktop, 026 control, idle debounce, CPU watch, bounded poster hint, input, active animation and cooling')
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    board=out/'work/tree/build/native-legacy-display'
    for file in (board/'CaihongGpuProbe.o',out/'kernel.macho'):
        assert b'cai-quiet27: samples=' in file.read_bytes()
    assert (board/'OpdCadence027.h').read_bytes()==(src/'OpdCadence027.h').read_bytes()
    assert 'opdWatch027(touchDelta, blTransition,' in (board/'PadCpuFreq.cpp').read_text()
    assert b'cai-poster-cpu27: reads=' in (out/'kernel.macho').read_bytes()
    for obj,symbol in [('NativeHidInput.late.o','_opd2404_upright027'),
                       ('PadCpuFreq.o','_opd2404_upright027'),
                       ('PadCpuFreq.o','_opd2404_poster_reads027')]:
        assert symbol in subprocess.check_output(['xcrun','nm',board/obj],text=True)
    print('PASS 027 staged CPU watch, governor and kernel')

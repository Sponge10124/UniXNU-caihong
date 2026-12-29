#!/usr/bin/env python3
"""Replay the actual OPD2404 GPU target selector with 031 and 032 gates."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit('usage: check-opd2404-cadence-032.py [build-directory]')
src = Path(__file__).resolve().parents[3] / 'drivers/opd2404-src'
probe = (src / 'CaihongGpuProbe.cpp').read_text()
body = probe[probe.index('        const unsigned instantPct ='):
             probe.index('        const unsigned interactiveFloor=')]
test = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "OpdCadence027.h"
#include "OpdTurnDemand029.h"
struct Model {
    unsigned padTopLevel=11, ceiling=11, level=1, temperature=560;
    uint64_t ns=10000000, sumNs=70000000, now=0, uiAnimHoldAbs=350000000, quiet=0;
    uint64_t uiAnimHoldUntil=0, ageNs=0, swapAgeNs=0, stepCooldownNs=0, fullBusyNs=0;
    unsigned avgPct=2, sumLatches=1, sumFenceMiss=0, sumOver8=0;
    unsigned padDisplayBoosts=0, fenceMissDelta=0, beforeMissDelta=0, over8Delta=0;
    int opd2404_panel_active_hz=120, native_touch_contacts=0;
    bool extended=true, observed=true, cooling=false, gpuTouchDelta=false, submitWake=false;
    bool gpuBlTransition=false, asleepAtWait=false, displayAwake=true, quietForNext=false;
    uint64_t busy=0;
    unsigned firstHint=0, opd2404_upright027=3;
    bool caiGpuPanel144() {return opd2404_panel_active_hz>=120;}
    struct { bool active=false; } demand;
    struct {
        unsigned quietSamples=0, quietMisses=0, quietPulses=0, poseChanges=0, poseWork=0, poseRaised=0;
    } caiCost;
    OpdQuiet027 lowRate;
    OpdTurnDemand029 turnDemand;
    void tick(){
        now+=ns;
        stepCooldownNs+=ns;
        const unsigned percent=unsigned(busy*100/ns);
""" + body + r"""
        level=target;
    }
};

static Model warm(){
    Model m;
    for(int n=0;n<20;n++) m.tick();
    assert(m.quietForNext && m.level==1);
    m.ns=2000000;
    m.busy=900000;
    m.beforeMissDelta=1;
    m.sumLatches=2;
    return m;
}

static void exits(){
    for (unsigned reason=0;reason<23;++reason) {
        Model m=warm();
        switch (reason) {
            case 0: m.gpuTouchDelta=true; break;
            case 1: m.native_touch_contacts=1; break;
            case 2: m.gpuBlTransition=true; break;
            case 3: m.opd2404_upright027=2; break;
            case 4: m.opd2404_upright027=4; m.submitWake=true; break;
            case 5: m.turnDemand.remaining=32000000; break;
            case 6: m.sumFenceMiss=1; break;
            case 7: m.fenceMissDelta=1; break;
            case 8: m.sumOver8=1; break;
            case 9: m.demand.active=true; break;
            case 10: m.level=4; break;
            case 11: m.displayAwake=false; break;
            case 12: m.asleepAtWait=true; break;
            case 13: m.observed=false; break;
            case 14: m.cooling=true; break;
            case 15: m.sumLatches=3; break;
            case 16: m.avgPct=4; break;
            case 17: m.busy=1000000; break;
            case 18: m.ns=3000001; m.busy=999999; break;
            case 19: m.sumNs=63999999; break;
            case 20: m.opd2404_upright027=0; break;
            case 21: m.opd2404_panel_active_hz=60; break;
            case 22: m.sumLatches=0; break;
        }
        m.tick();
        assert(!m.quietForNext && !m.caiCost.quietPulses);
        if(reason==0) assert(m.level>=8);
        if(reason==14) assert(m.level==1);
    }
    auto m=warm();
    m.tick();
    assert(m.quietForNext==bool(OPD_RUNTIME_032));
    assert(m.caiCost.quietPulses==unsigned(OPD_RUNTIME_032));
    // Never mask a second short pulse, even if a few quiet polls separate them.
    for (unsigned gap : {0u,5u,11u}) {
        auto next=m;
        next.ns=10000000; next.busy=0; next.beforeMissDelta=0;
        for(unsigned i=0;i<gap;++i) next.tick();
        next.ns=2000000; next.busy=900000; next.beforeMissDelta=1;
        next.tick();
        assert(!next.quietForNext && next.level>=10);
    }
    m.sumLatches=7; m.avgPct=12; m.fenceMissDelta=1; m.tick();
    assert(m.level==11);
    m.cooling=true; m.tick(); assert(m.level==1);
}

static void desktop(unsigned spikeEvery) {
    Model m;
    uint64_t durations[32]{}, busy[32]{};
    unsigned latches[32]{}, n=0, highMs=0;
    for(unsigned frame=0;frame<400;++frame) {
        // Fixed 50 ms cadence, 0.9 ms of GPU work per frame. Move only the
        // sampling boundary. No genuine wait on a GPU fence or late job.
        const bool early=frame>=20 && spikeEvery && frame%spikeEvery==0;
        const unsigned dts[]={12,12,12,early?12u:7u,early?2u:7u};
        unsigned end=0;
        for(unsigned k=0;k<5;++k) {
            const bool latch=(k==4);
            end+=dts[k];
            durations[n%32]=m.ns=dts[k]*1000000ull;
            busy[n%32]=m.busy=latch?900000:0;
            latches[n%32]=latch;
            ++n;
            m.sumNs=m.sumLatches=0;
            uint64_t sumBusy=0;
            for(unsigned j=0;j<32 && j<n && m.sumNs<64000000;++j) {
                const unsigned i=(n-j-1)%32;
                m.sumNs+=durations[i]; sumBusy+=busy[i]; m.sumLatches+=latches[i];
            }
            m.avgPct=unsigned(sumBusy*100/m.sumNs);
            m.beforeMissDelta=latch;
            m.ageNs=m.swapAgeNs=(latch?0:end)*1000000ull;
            if(frame>=20 && m.level>=10) highMs+=dts[k];
            m.tick();
        }
    }
    printf("032=%u spikePeriod=%u frames high=%u/19000ms preserved=%u\n",
           unsigned(OPD_RUNTIME_032),spikeEvery,highMs,m.caiCost.quietPulses);
    if (!spikeEvery) assert(!highMs && !m.caiCost.quietPulses);
    else if (spikeEvery==1) assert(highMs>18000 && m.caiCost.quietPulses<=1);
    else if (OPD_RUNTIME_032) assert(!highMs && m.caiCost.quietPulses>0);
    else assert(highMs>=5000 && !m.caiCost.quietPulses);
}
int main() {
    exits();
    for (unsigned spikeEvery : {0u,20u,8u,1u}) desktop(spikeEvery);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'replay'
    for flag in (0, 1):
        subprocess.run(['xcrun', '--sdk', 'macosx', 'clang++', '-std=c++17', '-Wall', '-Wextra',
                        '-Werror', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-DOPD_RUNTIME_027=1', '-DOPD_RUNTIME_028=1', '-DOPD_RUNTIME_029=1',
                        f'-DOPD_RUNTIME_032={flag}', '-I', src, '-x', 'c++', '-', '-o', exe],
                       input=test, text=True, check=True)
        subprocess.run([exe], check=True)
if len(sys.argv)==2:
    out = Path(sys.argv[1])
    stage = out/'work/tree/build/native-legacy-display'
    assert (stage/'OpdCadence027.h').read_bytes()==(src/'OpdCadence027.h').read_bytes()
    for binary in (stage/'CaihongGpuProbe.o', out/'kernel.macho'):
        assert b'cai-quiet32: pulses=' in binary.read_bytes()
print('PASS 032 20 Hz early wake isolation, 031 control, sustained bursts and 23 exit cases')

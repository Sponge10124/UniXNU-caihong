#!/usr/bin/env python3
"""Check real CPU-side Metal admission, A750 retirement counters and linked diagnostics."""
import runpy
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Run with assertions and optionally a staged build directory")
root = Path(__file__).resolve().parents[3]
metal = root / 'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2'
source = (metal / 'NativeAdrenoMetalV2.mm').read_text()
kernel = (root / 'drivers/opd2404-src/CaihongGpuProbe.cpp').read_text()
def block(s, start, stop):
    assert s.count(start) == 1, start
    pos=s.index(start)
    return s[pos:s.index(stop,pos)]
pool=block(source,'static dispatch_semaphore_t opdPosterSlots()', 'static inline BOOL nm_v2_is_cai_display_surface')
release=block(source,'    if (_opdHasPosterSlot) {', '    for (const auto &write : _opdRotWrites)')
assert 'dispatch_semaphore_wait(opdPosterSlots(),' in source
assert 'dispatch_time(DISPATCH_TIME_NOW, opdPosterTimeoutNs)' in source
assert source.count('dispatch_semaphore_signal(opdPosterSlots())')==1
assert 'opdIsMercuryPoster() && !_opdHasPosterSlot && _hasGpuCommands' in source
assert '![_queue _isOnSubmitQueue])' in source
program = r"""
#include <dispatch/dispatch.h>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "OpdFrameState.h"
static uint32_t native_touch_contacts=1;
static int opd2404_panel_active_hz=120;
static uint64_t now=1;
uint64_t mach_absolute_time(){return now;}
void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t;}
"""
program+=pool
program+=block(kernel,'static struct PadJobStart {', 'static struct PadJobTotals {')
program+="struct Poster { bool _opdHasPosterSlot=false; void retire() {\n"+release+" } };\n"
program+=block(kernel,'static struct {\n    uint64_t ticks;\n', 'struct CaiGpuDemand {')
program+='#if OPD_RUNTIME_016\n'+block(kernel,'static void caiTrackWall(', 'extern "C" void opd2404_job_retired(')
program+=r"""
int main(){
    static_assert(opdPosterTimeoutNs==16000000);
    static_assert(opdPosterInFlight==(OPD_RUNTIME_016?1:2));
    for (int landscape=0;landscape<2;landscape++)
        for(int flags=0;flags<16;flags++)
            for (unsigned draws:{3u,15u,17u}) {
                bool actual=opdPosterThrottle(landscape?3000:2120,landscape?2120:3000,
                        2,draws,flags&1,flags&2,flags&4,flags&8);
                assert(actual==(!flags && draws<=16));
            }
    Poster posters[3];
    auto tryNow=[](){return !dispatch_semaphore_wait(opdPosterSlots(),DISPATCH_TIME_NOW);};
    for(int i=0;i<opdPosterInFlight;i++) assert((posters[i]._opdHasPosterSlot=tryNow()));
    assert(!tryNow());
    posters[2].retire();
    assert(!tryNow());
    posters[0].retire();
    posters[0].retire();
    assert((posters[0]._opdHasPosterSlot=tryNow()));
    assert(!tryNow());
    for(auto &p:posters) p.retire();
    puts("PASS Metal MRT filtering, timeouts, balanced permits and repeated retirement");
    for(int hz:{120,144}) {
        opd2404_panel_active_hz=hz;
        caiCost={}; native_touch_contacts=1;
        const uint64_t f=19200000u/hz;
        caiGpuJobCost(30,1,3*f,0,true);
        caiGpuJobCost(31,1,3*f,1,true);
        caiGpuJobCost(31,1,3*f,0,false);
        caiGpuJobCost(31,0,3*f,0,true);
        caiGpuJobCost(31,9,4,0,true);
        caiGpuJobCost(31,1,19200001,0,true);
        assert(!caiCost.jobs);
        for(unsigned n:{1u,2u,4u}) {
            caiGpuJobCost(31,1,n*f+1,0,true);
            caiGpuJobCost(31,1,n*f+2,0,true);
        }
        native_touch_contacts=0; now+=650000001;
        caiGpuJobCost(31,1,6*f,0,true);
        assert(caiCost.jobs==6 && caiCost.late==5 && caiCost.ticks==14*f+3);
#if OPD_RUNTIME_016
        assert(caiCost.twice==3 && caiCost.four==1);
        now=100000000;
        PadJobStart &slot=padJobStarts[1];
        slot={65,876,now-10000000};
        caiTrackWall(slot,1,31,1,f+1,0,true);
        assert(slot.hostIssued && !caiCost.tracked);
        caiTrackWall(slot,65,31,1,f+1,0,true);
        assert(!slot.hostIssued && slot.tick==876 && caiCost.wallOnly==1);
        caiTrackWall(slot,65,31,1,f+1,0,true);
        slot.hostIssued=now-16000000;
        caiTrackWall(slot,65,31,1,2*f+1,0,true);
        slot.hostIssued=now-2000000;
        caiTrackWall(slot,65,31,1,100,1,true);
        slot.hostIssued=now-500000;
        caiTrackWall(slot,65,31,1,101,0,true);
        slot.hostIssued=now-100000;
        caiTrackWall(slot,65,31,1,f+1,0,false);
        assert(!slot.hostIssued && caiCost.tracked==3 && caiCost.unpaired==3);
        assert(caiCost.wallUs==26500 && caiCost.trackedTicks==3*f+100);
        assert(caiCost.wallLate==2 && caiCost.wallOnly==1);
#endif
    }
    puts("PASS confirmed A750 jobs, replay filtering, inertia, ticks and frame boundaries");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'pacing'
    for enabled in (0,1):
        sp.run(['xcrun','--sdk','macosx','clang++','-O1','-std=c++17','-Wall','-Wextra','-Werror',
                '-include','initializer_list','-Wno-unused-function','-Wno-unused-variable','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I',metal,'-DOPD_RUNTIME_016='+str(enabled),
                '-x','c++','-','-o',exe],input=program,text=True,check=True)
        sp.run([exe],check=True)
summarize=runpy.run_path(str(Path(__file__).with_name('report-opd2404-22G100.py')))['summarize']
record=summarize(['kernel cai-exec: ticks=1544444 over2=205 over4=53 cap=71 hz=120 private=3',
                  'kernel cai-scan: intervals=333 gaps=300/10/20/3',
                  'kernel cai-bw: state=2 meter=1 measured=16000 applied=15950',
                  'kernel cai-iris-root: prep=7 audit=0 live=176',
                  'poster nm-opd-wall: count=128 waited_us=83740 timeouts=4',
                  'kernel cai-cpu: stage=3 c2=1712 ddr=1 paths=4 below=0',
                  'kernel cai-panel: under=0/0 stuck=0 ubwc_err=1/0',
                  'kernel cai-key-watch: phase=1 polls=760 stalled=0 wakes=1'])['last_driver_fields']
assert record['cai-exec']==dict(ticks='1544444',over2='205',over4='53',cap='71',hz='120')
assert record['cai-scan']['gaps']=='300/10/20/3' and record['cai-bw']['applied']=='15950'
assert record['cai-iris-root']['live']=='176' and record['nm-opd-wall']['timeouts']=='4'
assert record['cai-cpu']['paths']=='4' and record['cai-panel']['ubwc_err']=='1/0' and record['cai-key-watch']['wakes']=='1'
print("PASS 016 numerical display, power, Iris, key and poster fields")
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    k=(out/'kernel.macho').read_bytes()
    m=(out/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    for marker in (b'cai-exec:', b'cai-wall:', b'cai-bw:', b'cai-cpu:',b'cai-scan:',b'cai-flow:',b'cai-queue:',b'cai-panel:',b'cai-key-watch:'):
        assert marker in k, marker
    assert b'nm-opd-wall:' in m and b'nm-opd-seed:' in m
    obj=out/'work/tree/build/native-legacy-display/CaihongGpuProbe.o'
    syms=sp.check_output(['nm','-u',obj],text=True)
    assert '_cai_dpu_health' in syms and '_opd2404_cpu_sample_016' in syms and '_cai_display_sample' not in syms
    print("PASS 016 linked measurements and live DPU/CPU sampling calls")

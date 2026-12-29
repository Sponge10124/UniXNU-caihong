#!/usr/bin/env python3
"""Replay the paired issue / completion path and GPU floors without touching hardware."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit('Use assertions and an optional output directory')
scripts=Path(__file__).resolve().parent
kit=scripts.parent/'package/board473'
source=scripts.parents[2]/'drivers/opd2404-src/CaihongGpuProbe.cpp'
gpu=source.read_text()
def portion(a,b):
    start=gpu.index(a)
    return gpu[start:gpu.index(b,start)]
test=r"""
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include "PadA750DcvsSource.h"
int opd2404_panel_active_hz;
unsigned native_touch_contacts;
uint64_t host=1000000000;
uint64_t mach_absolute_time() { return host; }
void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns=t; }
""" + portion('static constexpr unsigned padTopLevel','static uint32_t padDcvsState') + portion('static struct PadJobStart','static struct PadJobTotals') + portion('static void caiTrackWall(', '\n#endif\n\nextern "C" void opd2404_job_retired') + r"""
int main(){
    static_assert(padTopLevel==11 && padGpuMHz[11]==834);
    for (unsigned hz : {120u,144u}){
        opd2404_panel_active_hz=hz;
        const auto frame=1000000000ull/hz, limit=2000000000ull/hz;
        const unsigned ticks=19200000u/hz;
        CaiGpuDemand d{};
        caiCost={}; caiTouchLastAbs=0;
        auto poll=[&](uint64_t age=0,bool allow=true,unsigned cap=11) {
            return d.update(allow,true,true,0,1,host,age,cap);
        };
        auto finish=[&](unsigned dt,unsigned status=31,unsigned replay=0,bool ui=true,unsigned tag=7){
            host+=frame+1;
            auto &s=padJobStarts[7];
            s={7,0,host-2*frame};
            caiTrackWall(s,tag,status,1,1+dt,replay,ui);
        };
        finish(ticks+1,31,0,false);
        finish(ticks+1,30);
        finish(ticks+1,31,1);
        finish(ticks+1,31,0,true,71);
        finish(ticks);
        assert(!poll() && caiCost.wallOnly==1);
#if OPD_RUNTIME_020
        assert(!caiCost.execLateAt);
#endif
        finish(ticks+1);
        assert(!poll() && !poll());
        finish(ticks+1);
#if OPD_RUNTIME_020
        assert(poll()==11 && d.paced);
        host+=limit;
        assert(poll(limit)==11);
        ++host;
        assert(!poll());
        for(int block=0;block<6;++block) {
            finish(ticks+1); assert(!poll());
            finish(ticks+1); assert(poll()==11);
            switch(block){
                case 0: assert(!poll(limit+1)); break;
                case 1: assert(!poll(0,false)); break;
                case 2: assert(!poll(0,true,10)); break;
                case 3: d.resetPacing(); break;
                case 4: opd2404_panel_active_hz=60; assert(!poll()); break;
                case 5: opd2404_panel_active_hz=hz==120?144:120; assert(!poll()); break;
            }
            opd2404_panel_active_hz=hz;
            assert(!poll());
        }
        finish(ticks+1); assert(!poll());
        host+=4*frame;
        finish(ticks+1); assert(!poll());
        finish(ticks+1); assert(poll()==11);
        native_touch_contacts=1; assert(poll()==11 && !d.paced);
        native_touch_contacts=0;
        host+=650000001; assert(!poll());
#else
        assert(!poll());
#endif
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'pacing'
    for flag in (0,1):
        sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all','-DOPD_RUNTIME_016=1',
                '-DOPD_RUNTIME_018=1',f'-DOPD_RUNTIME_020={flag}','-I',kit,'-x','c++','-','-o',exe],
               input=test,text=True,check=True)
        sp.run([exe],check=True)
print('PASS 020 paired GPU overruns at 120/144 Hz, 019 control, hint-only, idle, thermal, wake and cap gates')
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    for file in [out/'kernel.macho',out/'work/tree/build/native-legacy-display/CaihongGpuProbe.o']:
        assert b'cai-paced20: samples=' in file.read_bytes()
    print('PASS 020 pacing markers in staged kernel and governor object')

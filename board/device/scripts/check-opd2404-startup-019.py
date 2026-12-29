#!/usr/bin/env python3
"""Replay CPU sleep/wake interleavings and the registration load filter, no USB."""
import sys
import subprocess
import tempfile
from pathlib import Path

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Assertions required, optional staged build")
scripts=Path(__file__).resolve().parent
src=scripts.parents[2]/'drivers/opd2404-src'
build=(scripts/'build-opd2404-22G100-board.py').read_text()
start=build.index('extern "C" void opd2404_gop_set_asleep(bool asleep) {')
end=build.index('extern "C" bool opd2404_gop_asleep(void) {',start)
fixture=r"""
#include <cstdint>
#include <cassert>
#include <cstdio>
using event_t=unsigned*;
constexpr unsigned kMillisecondScale=1000000, THREAD_UNINT=0, THREAD_AWAKENED=1, THREAD_WAITING=2, THREAD_CONTINUE_NULL=0;
static unsigned waitCase,sleeps,clears,blocks,signals,notices;
static bool logicalDisplayAsleep;
static void (*cai_display_demand)()=[]{++notices;};
static bool (*opd2404_gop_asleep)()=[]{return logicalDisplayAsleep;};
static event_t current;
extern "C" void opd2404_gop_set_asleep(bool);
static void thread_wakeup(event_t e){assert(e);++signals;}
static void clock_interval_to_deadline(unsigned ms,unsigned scale,uint64_t *end){*end=ms*scale;}
static void IOSleep(unsigned ms){assert(ms==8 || ms==16);sleeps+=ms;if(waitCase==4)opd2404_gop_set_asleep(true);}
static int current_thread(){return 0;}
static int assert_wait_deadline(event_t e,unsigned,uint64_t end) {
    assert(end==100000000);current=e;
    if(waitCase==1)opd2404_gop_set_asleep(false);
    return waitCase==3 ? 0 : THREAD_WAITING;
}
static void clear_wait(int,unsigned){++clears;}
static void thread_block(unsigned){++blocks;if(waitCase==2)opd2404_gop_set_asleep(false);}
#include "OpdStartup019.h"
""" + build[start:end] + r"""
int main(){
    for(unsigned i=0;i<512;++i){
        waitCase=i%4;
        opd2404_gop_set_asleep(true);
        signals=notices=blocks=clears=0;
        assert(opdCpuWait019(true,100)==(waitCase==0||waitCase==3));
        assert(clears==(waitCase==1) && blocks==(waitCase==0||waitCase==2));
        assert(current==&opdCpuEvent019);
        opd2404_gop_set_asleep(false);opd2404_gop_set_asleep(false);
        assert(notices==1 && signals==1);
    }
    waitCase=4;
    assert(opdCpuWait019(false,16) && sleeps==16);
    for(unsigned d=0;d<4;++d)for(unsigned raw=0;raw<=1000;++raw) {
        for(unsigned filt=0;filt<=1000;filt+=10){
            auto load=opdStartupLoad019(d,raw,filt,true,false,false,75000);
            assert(load>=filt && (load==filt || (load<=raw && raw>=320 && filt>=120 && d)));
            assert(opdStartupLoad019(d,raw,filt,true,false,false,85000)==filt);
            assert(opdStartupLoad019(d,raw,filt,true,false,false,0)==filt);
            assert(opdStartupLoad019(d,raw,filt,true,false,true,60000)==filt);
            assert(opdStartupLoad019(d,raw,filt,true,true,false,60000)==filt);
            assert(opdStartupLoad019(d,raw,filt,false,false,false,60000)==filt);
        }
    }
    assert(opdStartupLoad019(2,700,300,true,false,false,74000)==500);
    puts("PASS 019 CPU deadlines, display races, idle/hot/game limits and registration load");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    binary=Path(tmp)/'startup'
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror',
                    '-DOPD_RUNTIME_018=1','-DOPD_RUNTIME_019=1','-O1','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I',src,'-x','c++','-','-o',binary],
                   input=fixture,text=True,check=True)
    subprocess.run([binary],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1]);board=out/'work/tree/build/native-legacy-display'
    cpu=(board/'PadCpuFreq.cpp').read_text()
    for name in ('PadCpuFreq.o','CaihongDisplaySupport.o'):
        assert b'_opd_cpu_display_wake019' in (board/name).read_bytes()
    assert (src/'OpdStartup019.h').read_bytes()==(board/'OpdStartup019.h').read_bytes()
    assert 'opdCpuWait019(dispAsleep' in cpu and 'opdStartupLoad019(d, busy[d]' in cpu
    assert 'if (touchDelta || t - coldStart >= coldSpan) coldBoot = false;' in cpu
    assert '60000000000ull, &coldSpan' in cpu and 'if (dispAsleep)' in cpu
    if (out/'work/kern_exec.c').exists():
        assert 'opd_ls_complete(' not in (out/'work/kern_exec.c').read_text()
    print("PASS 019 power notification linked at both ends, startup bounds, full registration")

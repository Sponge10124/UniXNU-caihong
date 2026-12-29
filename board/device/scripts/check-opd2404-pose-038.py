#!/usr/bin/env python3
"""Replay a late orientation subscription followed by the first idle-lock."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit('Run with assertions and optionally a build directory')
root = Path(__file__).resolve().parents[3]
src = root / 'drivers/opd2404-src'
test = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "OpdPose019.h"
struct Desk {
    OpdPose019 pose{};
    OpdPoseCounters019 count{};
    uint64_t time=0, last=0;
    unsigned generation=0, sent=0, clear=0, portrait=0;
    int fail=-1;
    void tick(bool asleep=false,int x=0,int z=-988) {
        time+=20;
        uint64_t axes=uint16_t(x) | (uint64_t(uint16_t(z))<<32);
        pose.consume({axes,time,generation,asleep},time,1000,asleep,generation,count,
            [&](unsigned char *bytes,size_t n) {
                assert(!asleep && n==10 && bytes[0]==5);
                uint64_t stamp; memcpy(&stamp,bytes+2,8);
                assert(stamp>last && stamp==time-(bytes[1]?0:1));
                if(bytes[1]==fail){fail=-1;return false;}
                last=stamp;
                if(!bytes[1]) ++clear;
                if(bytes[1]==32) ++sent;
                if(bytes[1]==2) ++portrait;
                return true;
            });
    }
    void flat(unsigned n){while(n--) tick();}
    void wake() { tick(true); ++generation; ++pose.latched; }
    void start() {pose.latched=20;flat(15);assert(sent==1);}
};
int main(){
    Desk a;
    // 037-like face-up boot, three launch frames, active panel, then 29s asleep.
    a.pose.latched=3; a.flat(3750);
    a.pose.latched=242; a.flat(250);
    assert(a.pose.delivered==5 && a.portrait==2);
    unsigned before=a.sent;
    for(int i=0;i<1450;++i) a.tick(true);
    ++a.generation;
    a.flat(8);
    assert(a.sent==before && !a.clear); // no post-wake frame
    ++a.pose.latched; a.flat(200);
    assert(a.portrait==2 && a.pose.delivered==5 && a.pose.stable.resumePending);
    assert(a.sent==before+OPD_RUNTIME_038 && a.clear==OPD_RUNTIME_038);
    a.wake(); a.flat(220);
    assert(a.sent==before+OPD_RUNTIME_038 && a.clear==OPD_RUNTIME_038);
    for(int i=0;i<10;++i)a.tick(false,-960,-30);
    assert(a.pose.delivered==3 && !a.pose.stable.resumePending && a.count.resumed==1);
    for(int i=0;i<10;++i)a.tick(false,960,-30);
    assert(a.pose.delivered==4 && a.portrait==2);
#if OPD_RUNTIME_038
    assert(a.count.flatWakeArmed==1 && a.count.flatWakeSent==1);
    Desk b; b.start(); ++b.generation; b.flat(10);
    assert(!b.count.flatWakeArmed && !b.clear);
    b.wake();
    auto stale=[](unsigned char*,size_t){assert(false);return false;};
    b.pose.consume({0,b.time+1,b.generation-1,false},b.time+1,1000,false,b.generation,b.count,stale);
    b.pose.consume({0,b.time+2,b.generation,false},b.time+200,1000,false,b.generation,b.count,stale);
    assert(b.count.stale==2 && !b.count.flatWakeArmed);
    b.flat(4);assert(!b.clear);b.flat(10);assert(b.clear==1 && b.sent==2);
    for(int fail: {0,32}) {
        Desk r;r.start();r.wake();r.fail=fail;r.flat(20);
        assert(r.count.failed==1 && r.count.flatWakeSent==1 && r.clear==1 && r.sent==2);
    }
    Desk expired; expired.start();expired.time=150100;expired.wake();expired.flat(20);
    assert(!expired.count.flatWakeArmed && !expired.clear);
    Desk stalled;stalled.start();stalled.tick(true);++stalled.generation;stalled.flat(255);
    ++stalled.pose.latched;stalled.flat(10);stalled.wake();stalled.flat(10);
    assert(stalled.count.flatWakeArmed==1 && !stalled.clear);
    Desk repeated;repeated.start();repeated.wake();repeated.flat(2);repeated.wake();repeated.flat(20);
    assert(repeated.count.flatWakeArmed==1 && !repeated.clear);
    Desk seen;seen.start();for(int i=0;i<10;++i)seen.tick(false,-965,30);
    seen.flat(30);seen.wake();seen.flat(20);assert(!seen.count.flatWakeArmed);
    Desk down;down.start();down.wake();for(int i=0;i<10;++i)down.tick(false,0,990);
    down.flat(10);assert(!down.count.flatWakeSent && !down.clear);
    Desk gap;gap.start();gap.time+=2000;gap.flat(20);assert(!gap.count.flatWakeArmed);
    Desk noGen;noGen.start();noGen.tick(true);++noGen.pose.latched;noGen.flat(20);
    assert(!noGen.count.flatWakeArmed && !noGen.clear);
    puts("PASS 038 measured FaceUp edge, wake generation, freshness, expiry, retries and upright rotation");
#else
    puts("PASS 037 reproduced lost FaceUp edge on first wake");
#endif
}
"""
with tempfile.TemporaryDirectory(prefix='pose038-') as folder:
    for enabled in (0, 1):
        exe = Path(folder) / f'pose{enabled}'
        subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',src,
                        '-include','initializer_list','-DOPD_RUNTIME_019=1','-DOPD_RUNTIME_020=1',
                        '-DOPD_RUNTIME_023=1','-DOPD_RUNTIME_033=1','-DOPD_RUNTIME_036=1',
                        f'-DOPD_RUNTIME_038={enabled}', '-x','c++','-','-o',exe],
                       input=test, text=True, check=True)
        subprocess.run([exe],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    marker=b'cai-pose38: flat_wake_armed=%u sent=%u'
    for file in (out/'kernel.macho',out/'work/tree/build/native-legacy-display/hid-src/NativeHidInput.o'):
        assert marker in file.read_bytes(),file
    print('PASS 038 staged motion HID object and kernel markers')

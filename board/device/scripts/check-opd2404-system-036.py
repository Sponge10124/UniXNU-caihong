#!/usr/bin/env python3
"""Exercise the actual 036 orientation and power policies and verify the image."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions and an optional build directory")
root = Path(__file__).resolve().parents[3]
drivers = root / "drivers/opd2404-src"
fixture = r"""
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include "OpdPose019.h"
#include "OpdPower036.h"
#include "OpdPosterBurst029.h"

struct Desk {
    OpdPose019 p{};
    OpdPoseCounters019 c{};
    unsigned first = 0, time = 0;
    uint64_t last = 0;
    void step(unsigned latches, bool asleep = false, int x = 0, int z = -984, bool fail = false) {
        time += 20;
        p.latched = latches;
        uint64_t data = uint16_t(x) | (uint64_t(uint16_t(z)) << 32);
        p.consume({data,time,0,asleep},time,1000,asleep,0,c,[&](unsigned char *v,size_t n) {
            assert(!asleep && n == 10 && v[0] == 5);
            uint64_t stamp;
            memcpy(&stamp,v+2,8);
            assert(stamp > last && stamp <= time);
            if (fail) return false;
            if (v[1] == 2 && !first) first = time;
            last = stamp;
            return true;
        });
    }
};
int main() {
    Desk flat, noPanel, down, slept, upright, stalled, retry;
    for (unsigned i=1; i<=9500; ++i) {
        unsigned latches = i<3500 ? 3u : 16u;
        flat.step(latches);
        noPanel.step(2);
        down.step(latches,false,0,984);
        slept.step(latches,i==350);
        upright.step(latches,false,i>100 ? -970 : 0,i>100 ? -50 : -984);
        stalled.step(3);
        retry.step(latches,false,0,-984,i==751);
    }
    assert(flat.first==15020 && flat.c.flatBridge==4 && flat.p.flatBridgeWaves==4);
    assert(flat.p.delivered==5 && flat.c.flat==5);
    assert(!noPanel.first && !down.first && !slept.first && !upright.first);
    assert(stalled.c.flatBridge==1 && stalled.p.delivered==5);
    assert(retry.first==15040 && retry.c.failed==1 && retry.c.flatBridge==4);
    assert(upright.p.delivered==3);
    for (unsigned i=0;i<10;++i) upright.step(42,false,960,-60);
    assert(upright.p.delivered==4);
    unsigned hold=0;
    for (unsigned i=1;i<16;++i) assert(!opdDown036(hold,16,false));
    assert(opdDown036(hold,16,false) && !hold);
    for (unsigned n : {3u,5u,6u,8u,16u}) assert(opdDown036(hold,n,true) && !hold);
    for(unsigned bits=0;bits<256;bits++){
        bool awake=bits&1,valid=bits&2,cooling=bits&4,active=bits&8;
        unsigned row=bits&16 ? 8u : 6u, measured=bits&32 ? 534u : 0u;
        unsigned state=bits&64 ? 2u : 3u;
        assert(opdSeed036(state,row,measured,active,awake,valid,cooling)==((bits&127)==75));
    }
    assert(opdUnused036(false,false,1,1,1,82000,false));
    assert(opdUnused036(false,false,1,1,1,70000,true));
    assert(!opdUnused036(false,true,1,1,1,92000,true));
    assert(!opdUnused036(true,false,1,1,1,92000,true));
    assert(!opdUnused036(false,false,1,120,1,92000,true));
    for (int scenario=0;scenario<7;++scenario) {
        OpdPosterBurst029 b{};
        auto tick=[&](unsigned reads,int mc,bool awake=true,bool render=true,unsigned peak=1000){
            return b.update(reads,10000000ull,awake,false,mc,peak,false,false,render);
        };
        assert(!tick(6,94200));
        assert(!tick(8,95000));
        assert(b.reason==OpdPosterBurst029::Thermal);
        for(int i=0;i<23;++i) assert(!tick(8,95000));
        if(scenario==0) {
            assert(tick(8,89100));
            assert(!b.deferredRead && b.burst.remaining==80000000ull);
            assert(!tick(8,94100));
            assert(!tick(9,75000) && b.burst.cooldown);
        } else if(scenario==1) {
            assert(!tick(8,0) && !tick(8,82000));
        } else if(scenario==2) {
            assert(!tick(8,84000,false) && !tick(8,82000));
        } else {
            for (int j=0;j<52;++j)
                assert(!tick(8,scenario==3 ? 92000 : scenario==4 ? 94000 : 79000,
                             true,scenario!=5,scenario==6 ? 30u : 900u));
            assert(!tick(8,84000) && !b.deferredRead);
        }
    }
    puts("PASS 036 face-up boot bounds, retry, upright, thermal replay, sleep, GMU AB transitions");
}
"""
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / 'power036'
    flags = ['-DOPD_RUNTIME_%03d=1' % i for i in (19,20,23,27,28,29,30,32,33,34,35,36)]
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-O1',
                    '-include','initializer_list',*flags,'-I',drivers,'-x','c++','-','-o',exe],
                   input=fixture, text=True, check=True)
    subprocess.run([exe], check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1]).resolve()
    display=out/'work/tree/build/native-legacy-display'
    for header in ('OpdPower036.h','OpdCadence027.h','OpdPosterBurst029.h'):
        assert (display/header).read_bytes() == (drivers/header).read_bytes()
    cpu=(display/'PadCpuFreq.cpp').read_text()
    assert cpu.count('opdDown036(')==3 and 'opdUnused036(' in cpu
    assert b'dmc=%d/%d/%d/%d' in (out/'kernel.macho').read_bytes()
    assert b'dmc=%d/%d/%d/%d' in (display/'PadCpuFreq.o').read_bytes()
    for line in (out/'SHA256SUMS').read_text().splitlines():
        digest, path=line.split(None,1)
        assert hashlib.sha256((out/path).read_bytes()).hexdigest()==digest, path
    print('PASS 036 deployed CPU policy, kernel marker and payload checksums')

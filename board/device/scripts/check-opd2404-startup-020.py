#!/usr/bin/env python3
"""Exercise the actual cold pose bridge and event delivery on the host."""
from pathlib import Path
import sys,subprocess as sp,tempfile
src=Path(__file__).resolve().parents[3]/'drivers/opd2404-src'
cpp=r"""
#include <cassert>
#include <stdint.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "OpdPose019.h"
struct Fixture {
    OpdPose019 p{};
    OpdPoseCounters019 c{};
    std::vector<unsigned> codes;
    uint64_t t=0, last=0;
    bool fail=false;
    void step(int x,int y,int z,bool turned,unsigned latched,bool asleep=false) {
        t+=20;
        p.panelPortrait=turned;p.latched=latched;
        const uint64_t axes=uint16_t(x)|(uint64_t(uint16_t(y))<<16)|(uint64_t(uint16_t(z))<<32);
        p.consume({axes,t,0,asleep},t,1000,asleep,0,c,[&](unsigned char *b,size_t n){
            if(fail)return false;
            assert(!asleep && b[0]==5 && n==10);
            uint64_t stamp;memcpy(&stamp,b+2,8);assert(stamp>last && stamp<=t);last=stamp;
            codes.push_back(b[1]);return true;
        });
    }
};
int main(){
    Fixture flat,delayed,normal,locked,down,awake,rollback,single,tooLate;
    for (unsigned i=1;i<9800;++i) {
        // 019 first sample plateau and the 2120-wide first home animation.
        unsigned latched=i<3600?3u:3u+(i-3600)*2;
        flat.step(-94,-196,-958,true,latched);
        delayed.fail=i>3600 && i<3650;
        delayed.step(-94,-196,-958,true,latched);
        normal.step(i<100?-800:0,0,i<100?-100:-990,true,latched);
        locked.step(-94,-196,-958,false,latched);
        down.step(0,0,980,true,latched);
        awake.step(0,0,-980,true,latched,i==500);
        single.step(0,0,-980,true,10);
        tooLate.step(0,0,-980,i>6500,latched);
    }
    assert(flat.c.panel==1 && !flat.c.upright && flat.c.flat==2);
    assert((flat.codes==std::vector<unsigned>{32,2,32}));
    assert(delayed.c.panel==1 && delayed.c.failed && delayed.codes==flat.codes);
    assert(normal.c.upright && !normal.c.panel && !locked.c.panel && !down.c.panel);
    assert(!awake.c.panel && !single.c.panel && !tooLate.c.panel);
    for(unsigned i=0;i<10;i++)flat.step(-920,0,-20,false,0);
    assert(flat.codes.back()==8);
    puts("PASS 020 one bounded late portrait edge at startup, retry, lock, sleep, real pose and static-frame controls");
}
"""
with tempfile.TemporaryDirectory() as td:
    exe=Path(td)/'startup'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-Werror','-Wall','-Wextra',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-DOPD_RUNTIME_020=1','-I',src,
            '-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    sp.run([exe],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    for f in [out/'kernel.macho',out/'work/tree/build/native-legacy-display/NativeHidInput.late.o']:
        assert b'cai-start20: panel=' in f.read_bytes()
    print('PASS 020 cold orientation bridge linked')

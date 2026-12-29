#!/usr/bin/env python3
"""Exercise the rotation-start governor and check both 029 observables."""
from pathlib import Path
import subprocess, sys, tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit('usage: check-opd2404-presentation-029.py [build-dir]')
root = Path(__file__).resolve().parents[3]
drivers = root / 'drivers/opd2404-src'
test = r"""
#include <cassert>
#include "OpdTurnDemand029.h"
int main(){
    constexpr auto tick = 12000000ull;
    OpdTurnDemand029 d;
    for (unsigned p = 1; p <= 4; ++p) {
        for (unsigned q = 1; q <= 4; ++q) {
            d = {};
            assert(!d.take(p,tick,true,true,true));
            assert(!d.take(q,tick,true,false,false));
            assert(d.take(q,tick,true,true,false) == (p!=q));
            for (int i=0;i<100;i++) assert(!d.take(q,tick,true,true,true));
            assert(d.consumed == d.edges && d.edges == (p!=q));
        }
    }
    for (unsigned i = 0; i < 16; ++i){
        d = {};
        assert(!d.take(2,tick,true,true,true));
        assert(!d.take(3,tick,true,false,false));
        assert(d.take(3,tick,i&1,i&2,i&4) == bool((i&1) && (i&6)));
        assert(!d.take(3,0,true,true,true));
        assert(!d.take(4,400000000,true,true,true));
        assert(!d.take(4,tick,true,true,true));
        assert(!d.take(0,tick,true,true,true));
        assert(!d.take(1,tick,true,true,true));
    }
    d = {};
    d.take(1,tick,true,false,false);
    d.take(3,tick,true,false,false);
    assert(!d.take(3,32000000,true,false,false));
    assert(!d.take(3,32000000,true,true,true));
    assert(d.edges==1 && !d.consumed);
    for(unsigned cap=1;cap<=12;cap++) for(unsigned l=1;l<=12;l++)
    for(unsigned t=1;t<=cap;t++) for(bool work: {false,true}){
        const unsigned v=d.floor(work,l,t,cap);
        assert(v>=t && v<=cap);
        if(v!=t) assert(work && v==6 && l<6 && t<6);
        if(work && l<6 && t<6 && cap>=6) assert(v==6);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'turn'
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-I',drivers,
        '-fsanitize=undefined,address','-fno-sanitize-recover=all','-x','c++','-','-o',exe],
        input='#include <initializer_list>\n'+test,text=True,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv) == 2:
    out = Path(sys.argv[1])
    assert b'cai-turn29:' in (out/'kernel.macho').read_bytes()
    metal = out/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal'
    assert b'nm-opd-gallery29:' in metal.read_bytes()
print('PASS 029 rotation edge, first work, expiry, sleep, stable pose, floor and cap')

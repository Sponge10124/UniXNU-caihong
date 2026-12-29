#!/usr/bin/env python3
"""Check the shipping idle timeout selection and rate-limited stall reports."""
from pathlib import Path
import subprocess, sys, tempfile
if not __debug__ or len(sys.argv)>2:
    raise SystemExit('usage: check-opd2404-power-028.py [build-dir]')
d=Path(__file__).resolve().parents[3]/'drivers/opd2404-src'
source=(d/'CaihongGpuProbe.cpp').read_text()
assert 'padWaitForDisplayDemand(eligible || asleepAtWait,interval,previousTime)' in source
assert 'quietForNext = lightDesktop;' in source
test=r"""
#include <cassert>
#include <cstdio>
#include "OpdCadence027.h"
int main(){
    int changed=0;
    for(unsigned level=1;level<=11;level++)for(unsigned i=0;i<128;i++){
        const unsigned ms=opdGpuPoll028(i&1,i&2,i&4,i&8,i&16,level,i&32,i&64);
        const unsigned old=(i&1)?400:(i&2)?6:(i&4)?12:32;
        if(ms!=old){assert(i==28 && ms==20 && level==1);++changed;}
    }
    assert(changed==1);
    OpdQuiet027 q;
    for(int i=0;i<20;i++) q.update(true,12000000,72000000,1,1,1,false,false);
    assert(q.update(true,20000000,80000000,2,2,4,false,false));
    assert(!q.update(true,20000000,80000000,2,2,4,false,true));
    OpdHangNotice028 log;
    for(unsigned i=0;i<=1024;i++){
        assert(log.observe(i)==bool(i && (i<=4 || !(i&(i-1)))));
        assert(!log.observe(i)); assert(!log.observe(0)); assert(!log.observe(i));
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'power'
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++20','-DOPD_RUNTIME_028=1','-I',d,
        '-fsanitize=undefined,address','-fno-sanitize-recover=all','-x','c++','-','-o',exe],input=test,text=True,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)==2:
    image=(Path(sys.argv[1])/'kernel.macho').read_bytes()
    assert b'cai-poll28:' in image and b'cai-stall28:' in image
print('PASS 028 1408 GPU governor states, quiet exit on interaction, stall debounce through 1024')

#!/usr/bin/env python3
"""Replay the measured 019 clock drift and check the new board clock object."""
from pathlib import Path
import json, tempfile, sys, subprocess as sp
pkg=Path(__file__).resolve().parents[1]/'package'
out=Path(sys.argv[1]) if len(sys.argv)>1 else None
source=(pkg/'BoardClock.cpp').read_text()
body=source[source.index('bool calibratedTime('):source.index('// The time for the kernel')]
cpp=r"""
#include <cassert>
#include <cstdio>
#include "BoardClock.h"
""" +body+r"""
int main(){
    const uint32_t ref=29902, refUTC=1798431156;
    uint64_t now=0; uint32_t off=0;
    assert(calibratedTime(ref,1545,1798383803,&now));
    assert(opdClockFloor(ref,0,now,off));
    assert(now==1798416863 && refUTC-now==14293);
    off=0;
    assert(opdReference020(ref,ref,refUTC,BC_EMPTY,now,off));
    assert(now==refUTC && !opdClockFloor(ref,0,now,off));
    assert(!bc_time(ref+86400,off,&now) && now==refUTC+86400);
    for(unsigned n=0;n<100000;n+=13){
        off=0; now=refUTC+n+2;
        assert(!opdReference020(ref+n,ref,refUTC,0,now,off) && off==0);
        now=refUTC+n-100;
        assert(opdReference020(ref+n,ref,refUTC,0,now,off) && now==refUTC+n);
        assert(!bc_time(ref+n+180,off,&now) && now==refUTC+n+180);
    }
    off=0;
    assert(!opdReference020(12,ref,refUTC,BC_EMPTY,now,off));
    assert(opdClockFloor(12,BC_EMPTY,now,off) && now==OPD_RTC_FLOOR);
    off=0;
    assert(!opdReference020(UINT32_MAX,ref,refUTC,BC_EMPTY,now,off));
    assert(!opdReference020(ref,ref,OPD_RTC_FLOOR-1,BC_EMPTY,now,off));
    puts("PASS 020 RTC 14293s stale-floor control, new reference, valid later wall time, rollback and wake");
}
"""
with tempfile.TemporaryDirectory() as td:
    exe=Path(td)/'clock'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-DOPD_RUNTIME_020=1',
            '-DOPD_RTC_FLOOR=1798416863u','-I',pkg,'-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    sp.run([exe],check=True)
if out:
    clk=json.loads((out/'clock.json').read_text())
    assert (clk['counter'],clk['utc'])!=(1545,1798383803)
    board=out/'work/tree/build/native-legacy-display'
    stage=(board/'trimmed/BoardClock.cpp').read_text()
    assert body in stage and 'value &= ~kStore;' in stage
    args=json.loads((out/'payload.json').read_text())['kernel_args'].split()
    assert all(args.count(x)==1 for x in ('rtc-ref='+str(clk['counter']),'rtc-utc='+str(clk['utc'])))
    assert b'opdReference020' in (board/'BoardClock.o').read_bytes()
    print('PASS 020 RTC board object, volatile-only clock and packaged reference')

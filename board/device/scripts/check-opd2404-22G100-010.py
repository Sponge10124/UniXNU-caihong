#!/usr/bin/env python3
"""Replay the 010 staged USB and clock code. No device or system volume access."""
import json
from pathlib import Path
import subprocess as sp
import sys
import tempfile
from opd2404_product import walk

if not __debug__:
    raise SystemExit("Assertions required")
device = Path(__file__).resolve().parents[1]
root = device.parents[1]
out = Path(sys.argv[1]).resolve()
staged = out/'work/tree/build/native-legacy-display'
ref = json.loads((out/'clock.json').read_text())
counter, utc, floor = (ref[k] for k in ('counter','utc','floor'))
if len(sys.argv) > 2:
    assert f'{counter},{utc}' == sys.argv[2] and floor == int(sys.argv[3])
assert 0 < counter < utc <= floor <= 0xffffffff
usb = (staged/'qcom-dwc3/QcomDwc3.cpp').read_text()
clock = (staged/'trimmed/BoardClock.cpp').read_text()
assert 'if (!repeater(true, false)) { stage(-6); return false; }' in usb
assert 'value &= ~kStore;' in clock
assert b'cai-usb-phy: map=2' in (out/'kernel.macho').read_bytes()
def adt(path):
    return dict(walk(sp.check_output(['mtype','-i',path/'payload.img',
                                      '::/EFI/UniXNU/Payloads/kernel.macho.adt'])))
before, after = adt(root/'build/release-22G100'), adt(out)
p, q = (a['/product'][-1] for a in (before, after))
assert not set(p).difference(q) and all(q[k] == v for k,v in p.items())
j522_mode = '--j522-product-id' in sys.argv
if j522_mode:
    from opd2404_product import J522_PRODUCT_ID
    assert q['product-id'] == J522_PRODUCT_ID
    assert q.keys()-p.keys() == {'product-id','builtin-mics','medusa-overlay-app-capability','ui-overlay-app',
                                  'ui-pip','ui-pinned-app','ui-floating-live-app'}
else:
    assert 'product-id' not in q
    assert q.keys()-p.keys() == {'builtin-mics','medusa-overlay-app-capability','ui-overlay-app',
                                  'ui-pip','ui-pinned-app','ui-floating-live-app'}
assert set(after)-set(before) == {'/product/audio'}
assert set(after['/product/audio'][-1]) == {'name','acoustic-id'}
assert int.from_bytes(after['/chosen'][-1]['display-rotation'],'little') == 270
print('PASS retained OPD display identity, only audio and UI additions, rotation 270')
with tempfile.TemporaryDirectory() as temp:
    w = Path(temp)
    src = w/'replay.cpp'
    src.write_text(r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "BoardClock.h"
#include "PadUsbPhyTables.h"
struct Mapping { void release(){ ++released; } static int released; };
int Mapping::released;
struct Region {Mapping *map; volatile uint32_t *va;};
Mapping mapping;
uint32_t ram[3072],native_usb_stats[54];
int maps, failMap, writes, failWrite, reads, errors, readyAt, elapsed;
bool mapRegion(Region &r,uint64_t,uint64_t) {
    if (++maps==failMap) return false;
    r.map=&mapping; r.va=ram; return true;
}
struct Spmi {volatile uint32_t *core,*cnfg,*obs,*chn; int apid;};
bool spmiWrite(const Spmi &,uint8_t,uint8_t){ return ++writes!=failWrite; }
bool spmiRead(const Spmi &,uint8_t addr,uint8_t *result){
    assert(addr==kPadRepeaterStatus);
    ++reads;
    *result=reads<=errors || reads>=readyAt ? 0x80 : 0x01;
    return reads>errors;
}
void IODelay(int t){elapsed+=t;}
void IOSleep(int t){elapsed+=1000*t;}
void IOLog(const char *,...){}
""" + usb[usb.index('#include "OpdUsbRepeater.h"'):usb.index('void phyInit()')] +
    clock[clock.index('bool calibratedTime('):clock.index('// The time for the kernel')] + r"""
void reset() {
    Mapping::released=maps=failMap=writes=failWrite=reads=errors=elapsed=0;
    readyAt=1; ram[1]=1; ram[0x2000/4]=0x7fd00;
    native_usb_stats[8]=0;
}
int main(){
    for (int n=1;n<=13;++n) {
        reset();readyAt=n;
        assert(repeater(true,false)==(n<=12));
        assert(reads==(n>12?12:n) && writes==7 && Mapping::released==4);
        assert(elapsed<=8200 && (n!=1 || elapsed==50));
    }
    reset(); errors=2;assert(repeater(true,false) && reads==3 && writes==7);
    reset(); errors=3;assert(!repeater(true,false) && reads==3 && !native_usb_stats[8]);
    for(int i=1;i<=4;++i){
        reset();failMap=i;
        assert(!repeater(true,false) && Mapping::released==i-1 && !reads && !writes);
    }
    reset();ram[1]=0;assert(!repeater(true,false) && !writes && !reads && Mapping::released==2);
    for(int i=1;i<=7;++i){
        reset();failWrite=i;
        assert(!repeater(true,false) && !reads && writes==i && Mapping::released==4);
    }
    reset();assert(repeater(false,true) && !reads && writes==6 && !elapsed);
    puts("PASS actual USB repeater: ready, delayed, timeout, stale data, map and tune errors, unchanged role switch");
    uint64_t now=0;uint32_t offset=0;
    assert(!calibratedTime(1208,56550794,1798344745,&now));
    assert(!calibratedTime(1545,56550794,1798344745,&now));
    assert(calibratedTime(1545,1208,1798383466,&now) && now==1798383803);
    const uint32_t atBoot=REF_COUNTER+(OPD_RTC_FLOOR-REF_UTC)+10;
    assert(calibratedTime(atBoot,REF_COUNTER,REF_UTC,&now) && now==OPD_RTC_FLOOR+10);
    assert(!opdClockFloor(atBoot,0,now,offset) && !offset);
    assert(!calibratedTime(10,REF_COUNTER,REF_UTC,&now) || REF_COUNTER<=10);
    assert(opdClockFloor(10,BC_EMPTY,now,offset) && now==OPD_RTC_FLOOR);
    assert(!bc_time(130,offset,&now) && now==OPD_RTC_FLOOR+120);
    now=OPD_RTC_FLOOR-1;offset=0;assert(opdClockFloor(11,0,now,offset));
    assert(!opdClockFloor(UINT32_MAX,BC_EMPTY,now,offset));
    puts("PASS RTC reset samples, current anchor, volatile floor, wake progression and invalid range");
}
""")
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',staged/'qcom-dwc3','-I',device/'package','-I',root/'upstream/breezeczz-caihong/package',
            f'-DREF_COUNTER={counter}u',f'-DREF_UTC={utc}u',f'-DOPD_RTC_FLOOR={floor}u',
            src,'-o',w/'replay'],check=True)
    sp.run([w/'replay'],check=True)

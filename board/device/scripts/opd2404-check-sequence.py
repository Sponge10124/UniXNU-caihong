#!/usr/bin/env python3
"""Exercise the exact 22G100 touch journal and the device's report period policy on macOS."""
from pathlib import Path
import subprocess as sp
import tempfile

root=Path(__file__).resolve().parents[3]
pkg=root/'board/device/package'
driver=root/'drivers/opd2404-src'
src=(driver/'NativeHidInput.cpp').read_text()
start=src.index('if ((touchOnly || touchEnabled) && !motion && !caiLegacyHid) {')
period=src[start:src.index('#endif',start)]
assert src.index('IOHIDDevice::start(',start)>start
probe=(driver/'TouchProbe.cpp').read_text()
for token in ('"cai-poll-us"', '4167', '4000', '6000', '"touch-poll"'):
    assert token in probe and token in period
program=r'''
#include "OPDTouchSequence.h"
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace opdseq;
static unsigned pub=0, cfg=0, point=1, poll=1;
void PE_parse_boot_argn(const char *k,unsigned *v,unsigned n) {
    assert(n==4);
    if (!strcmp(k,"touch-point")) *v=point;
    else if (!strcmp(k,"touch-poll")) *v=poll;
    else {assert(!strcmp(k,"cai-poll-us")); if (cfg!=~0u) *v=cfg;}
}
void setProperty(const char *key,unsigned long long val,unsigned bits) {
    assert(bits==32 && !strcmp(key,"ReportInterval") && pub==0); pub=val;
}
unsigned rate(bool touchOnly=false, bool touchEnabled=true, bool motion=false, bool caiLegacyHid=false) {
    pub=0;
''' + period + r'''
    return pub;
}
static constexpr uint64_t ms=19200, offset=78231;
Observation native(uint64_t t,unsigned flags,int y,bool touching=true,unsigned id=4) {
    return {t,t+offset,t,id,55,flags,flags,32000,y,touching,touching,true,false,false};
}
void observe(Journal &j, const Observation &v, unsigned stages=8) {
    const auto now=v.absolute+ms*3;
    const auto s=v.original;
    if (stages>0) trace(j,0,0x05238100,s,0,11,1,now,ms*120);
    if (stages>1) trace(j,0,0x05238144,s,0,0,0,now,ms*120);
    if (stages>2) trace(j,0,0x0523814a,s,0,0,0,now,ms*120);
    if (stages>3) trace(j,0,0x05238044,s,0,0,0,now,ms*120);
    if (stages>4) trace(j,0,0x2b8a0004,v.absolute,0,0,0,now,ms*120);
    if (stages>5) trace(j,0,0x052380c0,s,0,1,0,now,ms*120);
    if (stages>6) trace(j,1,0x05238080,s,11,0,0,now,ms*120);
    if (stages>7) trace(j,1,0x2b870104,0,11ull|(1ull<<32),0,v.absolute,now,ms*120);
}
int main(){
    cfg=~0u; assert(rate()==4167 && rate(true,false)==4167);
    assert(!rate(false,false) && !rate(false,true,true) && !rate(false,true,false,true));
    point=0; assert(!rate()); point=1; poll=0; assert(!rate()); poll=1;
    for (cfg=0;cfg<=6500;++cfg) assert(rate()==(!cfg?0:cfg>=4000 && cfg<=6000?cfg:4167));
    puts("PASS report period, 6501 override values, defaults, non-panel and IRQ controls");
    Journal j{};
    uint64_t tm=10*ms;
    auto down=native(tm,0x807,65530);
    j.add(down,tm); observe(j,down);
    for (int i=1;i<=720;++i) {
        tm+=80000;
        auto m=native(tm,0x804,65530-75*i);
        j.add(m,tm);
        // Wrong process, report type, failed enqueue and mixed-up times must not count.
        trace(j,1,0x05238100,m.original,0,11,0,tm,ms*120);
        trace(j,0,0x05238100,m.original,0,3,0,tm,ms*120);
        trace(j,0,0x052380c0,m.original,1,0,0,tm,ms*120);
        trace(j,1,0x2b870104,0,11,0,m.original,tm,ms*120);
        trace(j,1,0x2b870104,0,3,0,m.absolute,tm,ms*120);
        unsigned count=(i-1)%9;
        observe(j,m,count); observe(j,m,count);
    }
    tm+=80000;
    auto up=native(tm,0x803,11530,false);
    j.add(up,tm);
    auto copy=j.best;
    assert(copy.px==2472 && copy.moves==720 && copy.tagged==720 && copy.gap==80000);
    assert(copy.up && copy.down && !copy.clock && !copy.mismatch && !copy.wrong);
    for (unsigned h=0;h<=UIKit;h++) {
        assert(copy.passed[h]==(8-h)*80 && copy.bounds[h]==Down);
    }
    observe(j,up);
    for (unsigned h=0;h<=UIKit;h++) assert(j.best.bounds[h]==(Down|Lift));
    for (unsigned h=QueueBegin;h<HopCount;h++) assert(!j.best.passed[h] && !j.best.bounds[h]);
    trace(j,1,0x2b8701a8,0,1,0,0,tm+10*ms,120*ms);
    trace(j,1,0x2b8701a8,0,2,0,0,tm+18*ms,120*ms);
    trace(j,1,0x2b870180,0,0,0,0,tm+30*ms,120*ms);
    trace(j,1,0x2b870180,0,0,0,0,tm+160*ms,120*ms);
    trace(j,1,0x2b87010c,0,0,0,0,tm+58*ms,120*ms);
    assert(j.best.allow==1 && j.best.deny==1 && j.best.revoke==1 && j.best.gesture==1 && j.best.link==1);
    assert(j.best.late==3*ms);
    puts("PASS distinct absolute/original clocks, 720 moves, 8 independent stages, duplicate suppression, bounds and gesture window");
    tm+=220*ms;
    auto tap=native(tm,7,35000);
    j.add(tap,tm); observe(j,tap);
    tm+=50*ms;
    j.add(native(tm,3,35000,false),tm);
    assert(j.best.serial==copy.serial && j.best.moves==720 && j.best.passed[UIKit]==80);
    Journal b{};
    b.add(down,tm);
    auto bad=native(down.absolute,4,35000);
    bad.child++; bad.identity++; bad.finger=false; bad.update=true;
    b.add(bad,tm);
    assert(b.current.clock==1 && b.current.mismatch==1 && b.current.unexpected==1 && b.current.wrong==1 && b.current.didUpdate==1);
    bad.multiple=true; b.add(bad,tm);
    assert(b.multi==1 && b.interrupted==1 && !b.active);
    b.add(down,tm); b.add(native(tm,4,32000,true,30),tm); assert(b.invalid==1 && !b.active);
    b.add(down,tm); b.add(native(tm,4,32000,true,5),tm); assert(b.orphan==1 && !b.active);
    Journal c{}; c.add(down,tm); c.add(native(tm,128,12000),tm);
    assert(!c.active && c.interrupted==1 && c.best.cancelled==1 && !c.best.up);
    assert(c.acquire()); observe(c,down); c.release(); assert(c.contention==8);
    puts("PASS tap retention, duplicate time, parent/child skew, identity change, multi-contact, cancel, invalid IDs and nonblocking contention");

    // A synthetic edge drag with the move count in IMG_9231. Vary the
    // downstream behaviour independently of the 25 successful fetches.
    Journal d{};
    auto post=[&](unsigned code,uint64_t a1,uint64_t a2,unsigned arg3=0) {
        trace(d,1,code,a1,a2,arg3,0,tm+16*ms,120*ms);
    };
    for (int i=0;i<=26;++i) {
        tm+=8*ms;
        auto v=native(tm,i==0?0x807:i==26?0x803:0x804,65500-1250*i,i!=26);
        d.add(v,tm); observe(d,v);
        if (i>0 && i<26 && !(i%2)) continue; // no distinct dispatch for coalesced samples
        trace(d,0,0x2b8700f4,11,tm,0,0,tm,120*ms);
        post(0x2b8700f4,3,tm);
        post(0x2b8701ac,1<<16,tm); // no enclosing dispatch
        post(0x2b8700f4,11,tm);
        post(0x2b8701ac,1,tm);    // not a touch
        if (i==1) post(0x2b8701ac,1<<16,tm+2); // outside tolerance
        else if (i==3) post(0x2b8701ac,0,tm); // empty window list
        else if (i!=5) {
            post(0x2b8701ac,1<<16,tm+(i==7)-(i==9));
            post(0x2b8701ac,1<<16,tm);
        }
        post(0x2b8700f8,11,tm,i==5?0x1e:1);
        post(0x2b8700f8,11,tm,1);
        post(0x2b8701ac,1<<16,tm); // already closed
        post(0x2b8701a8,0,0);
    }
    const auto &r=d.best;
    assert(r.moves==25 && r.passed[UIKit]==25 && r.passed[QueueBegin]==13 && r.passed[QueueEnd]==13);
    assert(r.shouldSend==12 && r.flags==0x1e && r.passed[AppTouch]==11 && r.withWindow==10);
    assert(r.rounded==2 && r.queueLag==16*ms && r.queueCalls==15 && r.deny==15);
    for (unsigned h=QueueBegin;h<HopCount;h++) assert(r.bounds[h]==5);
    assert(!r.transition && !r.ticks && !r.progress && !r.changes);
    post(0x2b840344,0,0);
    for (unsigned k=0;k<6;k++) { post(0x2b840340,0,0); post(0x2b840350,k/2,0); }
    tm+=150*ms;
    post(0x2b840340,0,0);
    assert(r.transition==1 && r.ticks==6 && r.progress==6 && r.changes==2);
    puts("PASS synthetic 25 fetches / 13 queue moves / 12 eligible / 11 app touches / 10 with windows, 1-tick rounding, time window and Cover Sheet progress");
}
'''
with tempfile.TemporaryDirectory(prefix='opd-seq-') as tmp:
    exe=Path(tmp)/'check'
    sp.run(['xcrun','clang++','-x','c++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',pkg,'-','-o',exe],
           input=program,text=True,check=True)
    sp.run([exe],check=True)

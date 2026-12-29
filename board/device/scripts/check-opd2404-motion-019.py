#!/usr/bin/env python3
"""Replay OPD2404 report 5 using the board driver's producer, timer and sender."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Run with assertions and an optional staged build directory")
drivers=Path(__file__).resolve().parents[3]/"drivers/opd2404-src"
source=(drivers/"NativeHidInput.cpp").read_text()

def part(begin,end):
    pos=source.index(begin)
    return source[pos:source.index(end,pos)]

test=r"""
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <thread>
#include <atomic>
#include <vector>
#include <cstdio>
#include "OpdPose019.h"
static uint64_t clockMs;
static bool off,failAlloc;
static uint32_t generation;
static bool opd2404_gop_asleep(){return off;}
static uint32_t opd2404_gop_wake_gen(){return generation;}
static uint64_t mach_absolute_time(){return clockMs;}
static OpdPoseSource019 opdPoseSource019;
static OpdPoseCounters019 opdPoseCounts019;
static volatile uint32_t caiHid[4][4],opdPose[4];
static uint64_t caiSamples[2];
static int32_t caiMag[3];
static uint32_t caiMagSeq;
""" +part('namespace CaiMotion {','inline unsigned orientation(')+ " }\n" +part('extern "C" void cai_motion_sample(', 'extern "C" void cai_motion_log(')+r"""
enum { kIODirectionNone, kIOReturnNoMemory=1, kIOReturnSuccess=0 };
struct IOBufferMemoryDescriptor {
    unsigned char data[10];
    static IOBufferMemoryDescriptor *withBytes(unsigned char *bytes, size_t n, int){
        assert(n==10);
        if(failAlloc)return nullptr;
        auto *copy=new IOBufferMemoryDescriptor{};
        memcpy(copy->data,bytes,n);
        return copy;
    }
};
#define OSSafeReleaseNULL(p) do{delete (p); (p)=nullptr;}while(0)
struct Hid {
    OpdPose019 pose;
    uint64_t orientationRefresh=1000;
    bool failRise=false;
    std::vector<unsigned> flags;
    uint64_t stamp=0;
    int submitReport(IOBufferMemoryDescriptor *b) {
        assert(!off && b->data[0]==5);
        if(failRise && b->data[1])return -1;
        uint64_t t=0;
        memcpy(&t,b->data+2,8);
        assert(t>stamp && t<=clockMs && !(b->data[1]&1u));
        stamp=t;
        flags.push_back(b->data[1]);
        return 0;
    }
""" +part('    void poseTick019() {','\n#endif\n    void motionTick()')+r"""
    void feed(const int32_t *raw, unsigned n=1) {
        while(n--) {
            clockMs+=20;
            cai_motion_sample(0,raw,uint32_t(clockMs/20));
            poseTick019();
        }
    }
};
int main() {
    // 018 final observed posture +271,+124,-948 mg. 018 maps that to
    // portrait for 90 seconds and repeatedly rearms the portrait flag.
    const int32_t flat[]={-2658,-1216,9297};
    const int32_t down[]={0,0,-9807}, portrait[]={0,9807,0};
    const int32_t left[]={9807,0,0},right[]={-9807,0,0},upside[]={0,-9807,0};
    const int32_t diagonal[]={7000,-7000,0};
    OpdOrientation old;
    for(unsigned t=20;t<=1000;t+=20)
        old.next(CaiMotion::pack(flat,false,t),t,1000);
    assert(old.bootstrap && old.last==1);
    Hid h;
    h.feed(flat,10000);
    assert(h.flags.size()==1 && h.flags[0]==32 && opdPose[1]==0 && opdPose[3]==0);
    assert(opdPoseCounts019.flat==1 && !opdPoseCounts019.upright);
    h.feed(diagonal,300);
    assert(h.flags.size()==1);
    h.feed(portrait,4);
    assert(h.flags.size()==1);
    h.feed(portrait);
    assert(h.flags.back()==2);
    h.feed(upside,6);h.feed(left,6);h.feed(right,6);h.feed(down,6);
    assert((h.flags==std::vector<unsigned>{32,2,4,8,16,64}));
    assert(opdPoseCounts019.upright==4 && opdPoseCounts019.flat==2);
    puts("PASS 018 false flat seed reproduced, 019 held flat, ambiguity, six measured poses and first upright edge");

    h.feed(portrait,6);
    auto count=h.flags.size();
    off=true;
    h.feed(left,60);
    assert(h.flags.size()==count && opdPoseCounts019.sleeping==60);
    // Capture one more sample while off, then wake before the timer runs.
    clockMs+=20;
    cai_motion_sample(0,left,42);
    off=false;
    ++generation;
    h.poseTick019();
    assert(h.flags.size()==count && opdPoseCounts019.stale==1);
    h.feed(portrait,4);
    assert(h.flags.size()==count);
    failAlloc=true;
    h.feed(portrait);
    assert(h.flags.size()==count);
    failAlloc=false;h.failRise=true;
    h.feed(portrait);
    assert(h.flags.size()==count+1 && h.flags.back()==0);
    h.failRise=false;
    h.feed(portrait);
    assert(h.flags.size()==count+2 && h.flags.back()==2);
    assert(opdPoseCounts019.resumed==1 && opdPoseCounts019.failed==2);
    count=h.flags.size();
    h.poseTick019();
    h.feed(portrait,100);
    assert(h.flags.size()==count);
    clockMs+=50;
    cai_motion_sample(0,left,44);
    clockMs+=500;
    h.poseTick019();
    assert(h.flags.size()==count && opdPoseCounts019.stale==2);
    h.feed(right,6);
    assert(h.flags.size()==count+1 && h.flags.back()==16);
    puts("PASS 019 sleep, generation, deferred sample, failed clear and rise, exact ten-byte report order");

    Hid late;
    late.feed(left,4500);
    count=late.flags.size();
    late.feed(left,200);
    assert(late.flags.size()==count);
    late.feed(left,50);
    assert(late.flags.size()==count+2 && late.flags.back()==8);
    late.feed(left,5000);
    count=late.flags.size();
    late.feed(left,300);
    assert(late.flags.size()==count);
    ++generation;
    late.feed(left,5);
    assert(late.flags.size()==count+2 && late.flags.back()==8);
    puts("PASS 019 bounded late-client upright refresh and post-window wake");

    OpdPoseSource019 src{};
    OpdPoseSample019 sample{};
    assert(!src.read(sample));
    std::atomic<bool> done{false};
    std::thread writer([&]{
        for(uint32_t i=1;i<=200000;++i)src.publish({i*13ull,i,i+4u,bool(i&1)});
        done.store(true);
    });
    do {
        if(src.read(sample))assert(sample.axes==sample.time*13 && sample.generation==sample.time+4 &&
            sample.asleep==bool(sample.time&1));
    }while(!done.load());
    writer.join();
    assert(src.read(sample) && sample.time==200000);
    puts("PASS 019 coherent producer and timer samples");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    out=Path(tmp)/"motion"
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++17","-O1","-Wall","-Wextra","-Werror",
            "-DOPD_RUNTIME_019=1","-fsanitize=address,undefined","-fno-sanitize-recover=all",
            "-I",drivers,"-x","c++","-","-o",out],input=test,text=True,check=True)
    sp.run([out],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    for f in (out/"kernel.macho",out/"work/tree/build/native-legacy-display/NativeHidInput.late.o"):
        assert b"cai-pose19: upright=" in f.read_bytes(), f
    print("PASS 019 pose path in HID object and staged kernel")

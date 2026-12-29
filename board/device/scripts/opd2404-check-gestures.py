#!/usr/bin/env python3
"""Replay the board driver's dispatch code against host objects, without IOKit or hardware."""
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
package = here.parents[2] / "board/device/package"
source = (package / "OPDTouchDriver.cpp").read_text()
# Only skip the IOKit includes and the kernel-specific size check. Run the
# complete driver unmodified, including its counters, private methods and state.
start = source.index('extern "C"')
assert source.index("class OPDTouchDriver") > start
cpp = r"""
#include "OPDTouchEventTypes.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

using IOFixed = int32_t;
using IOOptionBits = uint32_t;
#define OSDeclareDefaultStructors(name)
#define OSDefineMetaClassAndStructors(name, parent)
void IOLog(const char *) {}
struct IOService {};
struct OSObject {
    virtual bool metaCast(const char *) const { return false; }
    virtual ~OSObject() = default;
};
struct OSArray {
    std::vector<OSObject *> entries;
    unsigned getCount() const { return unsigned(entries.size()); }
    OSObject *getObject(unsigned i) const { return entries.at(i); }
};

// Independent wire constants. Unexpected field requests or writes fail.
constexpr unsigned digitizer = 11, finger = 2, positionBit = 4;
constexpr unsigned cancelBit = 128, edgeBit = 0x800, downMask = 7, upMask = 3;
constexpr int full = 65536, mid = full / 2;
struct IOHIDEvent : OSObject {
    unsigned kind = digitizer, transducer = finger, id, mask;
    unsigned identity = 2, button = 0, childMask = 0;
    bool integrated = false, range = false, builtIn = false;
    int pressure = -1;
    bool touch, collection = false, writable = true;
    int x, y;
    OSArray *children = nullptr;
    unsigned writes = 0;
    IOHIDEvent(unsigned index, unsigned flags, bool tip, int px=mid, int py=mid)
        : id(index), mask(flags), touch(tip), x(px), y(py) {}
    bool metaCast(const char *name) const override { return !strcmp(name,"IOHIDEvent"); }
    unsigned getType() const { return kind; }
    OSArray *getChildren() const { return children; }
    int32_t getIntegerValue(unsigned key) const {
        assert(kind == digitizer);
        switch (key) {
            case 4: return builtIn;
            case 0xb0003: return button;
            case 0xb0004: return transducer;
            case 0xb0005: return id;
            case 0xb0006: return identity;
            case 0xb0007: return mask;
            case 0xb0008: return range;
            case 0xb0009: return touch;
            case 0xb0016: return collection;
            case 0xb0018: return childMask;
            case 0xb0019: return integrated;
            default: assert(false);
        }
    }
    IOFixed getFixedValue(unsigned key) const {
        if (key == 0xb000a) return pressure;
        assert(kind == digitizer && (key == 0xb0000 || key == 0xb0001));
        return key == 0xb0000 ? x : y;
    }
    // A call to a coordinate/pressure setter is a compile-time failure.
    void setFixedValue(unsigned, IOFixed) = delete;
    void setIntegerValue(unsigned key, int32_t value) {
        assert(kind == digitizer && key == 0xb0007);
        assert(unsigned(value) == (mask|edgeBit));
        ++writes;
        if (writable) mask = unsigned(value);
    }
};
struct IOHIDEventDriver {
    virtual ~IOHIDEventDriver() = default;
    bool ready = true;
    unsigned queueSize = 0;
    void setProperty(const char *name, unsigned long long n, int width) {
        assert(!strcmp(name,"QueueSize") && width == 32); queueSize = n;
    }
    IOService *provider = nullptr;
    unsigned starts = 0, dispatches = 0;
    IOHIDEvent *expected = nullptr;
    unsigned expectedMask = 0;
    std::vector<unsigned> childMasks;
    static constexpr unsigned options = 0x12804022;
    virtual bool handleStart(IOService *p) {
        ++starts;
        provider = p;
        return ready;
    }
    virtual void dispatchEvent(IOHIDEvent *event, IOOptionBits opts) {
        // Check masks at the instant the superclass receives the event.
        ++dispatches;
        assert(event == expected && opts == options);
        if (!event) return;
        assert(event->mask == expectedMask);
        size_t i = 0;
        if (event->children) {
            for (OSObject *o : event->children->entries) {
                auto *child = dynamic_cast<IOHIDEvent *>(o);
                if (child) assert(child->mask == childMasks.at(i++));
            }
        }
        assert(i == childMasks.size());
    }
    void send(IOHIDEvent *ev, unsigned mask, std::initializer_list<unsigned> children = {}) {
        expected = ev;
        expectedMask = mask;
        childMasks = children;
        unsigned before = dispatches;
        dispatchEvent(ev, options);
        assert(dispatches == before + 1);
    }
};
""" + f'#line {source[:start].count(chr(10))+1} "OPDTouchDriver.cpp"\n' + source[start:] + r"""

struct Group : IOHIDEvent {
    OSArray list;
    Group(unsigned flags, std::initializer_list<OSObject *> items)
        : IOHIDEvent(0, flags, true), list{items} {
        collection = true;
        children = &list;
    }
};
static unsigned gestures = 0;
static void compareFields(const IOHIDEvent &a,const IOHIDEvent &before,bool tagged) {
    assert(a.kind==before.kind && a.transducer==before.transducer && a.id==before.id);
    assert(a.identity==before.identity && a.button==before.button && a.childMask==before.childMask);
    assert(a.integrated==before.integrated && a.range==before.range && a.builtIn==before.builtIn);
    assert(a.pressure==before.pressure && a.touch==before.touch && a.collection==before.collection);
    assert(a.x==before.x && a.y==before.y && a.children==before.children);
    assert(a.mask==(before.mask|(tagged?edgeBit:0u)));
    assert(a.writes==before.writes+unsigned(tagged && !(before.mask&edgeBit)));
}
static void swipe(IOHIDEventDriver &driver,unsigned id,int x,int y,bool edge) {
    const unsigned flag=edge?edgeBit:0;
    unsigned before[8];
    for(unsigned i=0;i<8;++i)before[i]=opd_gesture_stats[i];
    auto frame=[&](unsigned mask,bool down,int px,int py) {
        IOHIDEvent f(id,mask,down,px,py);
        f.pressure=1234; f.range=!down; f.identity=19; f.button=0x12;
        // The native collection position, type and mask can be independent
        // of the changed child. In particular the position can be a centroid.
        Group g(mask|0x20040,{&f});
        g.identity=11;g.id=27;g.childMask=0x5123;g.range=down;g.touch=down;
        g.x=mid+5;g.y=mid+9;g.pressure=333;g.integrated=true;g.button=5;
        IOHIDEvent f0=f, g0=g;
        driver.send(&g,g0.mask|flag,{mask|flag});
        compareFields(f,f0,edge);
        compareFields(g,g0,edge);
    };
    frame(downMask,true,x,y);
    frame(0,true,x,y);
    frame(positionBit,true,mid,mid);
    frame(positionBit|0x4000,true,1,full-1);
    frame(upMask,false,1,full-1);
    assert(opd_gesture_stats[1]==before[1]+1 && opd_gesture_stats[2]==before[2]+2);
    assert(opd_gesture_stats[3]==before[3]+1 && opd_gesture_stats[4]==before[4]+unsigned(edge));
    assert(opd_gesture_stats[5]==before[5]+unsigned(edge) && opd_gesture_stats[7]==before[7]);
    ++gestures;
}
int main() {
    OPDTouchDriver owner,other;
    IOHIDEventDriver &driver=owner;
    IOService provider;
    driver.ready=false;
    assert(!driver.handleStart(&provider) && !driver.queueSize && !opd_gesture_stats[0]);
    driver.ready=true;
    assert(driver.handleStart(&provider) && driver.queueSize==65536 && opd_gesture_stats[0]==1);
    constexpr int left=48*65536/3048,top=48*65536/2032;
    for(unsigned id=1;id<=10;++id) {
        for(int d:{-1,0,1}) {
            swipe(driver,id,left+d,mid,d<0);
            swipe(driver,id,full-left+d,mid,d>0);
            swipe(driver,id,mid,top+d,d<0);
            swipe(driver,id,mid,full-top+d,d>0);
        }
        for(int x:{0,mid,full})for(int y:{0,mid,full})swipe(driver,id,x,y,x!=mid||y!=mid);
    }
    for(unsigned id=0;id<=255;++id)swipe(driver,id,mid,full-1,true);
    // The same identifier on a different device cannot inherit edge state.
    IOHIDEvent a(8,7,true,5,mid),b(2,7,true),vendor(3,0x55,false);
    vendor.kind=1;
    Group on(7,{&a,&b,&vendor});
    driver.send(&on,0x807,{0x807,7,0x55});
    IOHIDEvent independent(8,4,true);
    other.send(&independent,4);
    IOHIDEvent b1(2,4,true,0,0),a1(8,4,true);
    Group drag(0x44,{&b1,&a1});
    driver.send(&drag,0x844,{4,0x804});
    IOHIDEvent a2(8,3,false),b2(2,4,true,0,0);
    Group lift(7,{&a2,&b2});
    driver.send(&lift,0x807,{0x803,4});
    IOHIDEvent reused(8,7,true);
    Group again(7,{&reused});
    driver.send(&again,7,{7});
    IOHIDEvent cancel(8,cancelBit,false);
    Group stop(cancelBit,{&cancel});
    driver.send(&stop,cancelBit,{cancelBit});
    // Late native events and other providers' children are forwarded once.
    IOHIDEvent late(8,4,true);
    driver.send(&late,4);
    IOHIDEvent solo(1,downMask,true,mid,0);
    driver.send(&solo,0x807);
    Group cancelAll(cancelBit,{});
    driver.send(&cancelAll,cancelBit);
    IOHIDEvent after(1,positionBit,true);
    driver.send(&after,positionBit);
    IOHIDEvent preset(3,0x807,true,mid,1);
    Group tagged(0x807,{&preset});
    driver.send(&tagged,0x807,{0x807});
    assert(!preset.writes && !tagged.writes);
    IOHIDEvent bad(3,0x84,false);
    driver.send(&bad,0x884);
    IOHIDEvent post(3,4,true);
    driver.send(&post,4);
    IOHIDEvent key(0,0x32,false);
    key.kind=3;
    driver.send(&key,0x32);
    driver.send(nullptr,0);
    assert(!key.writes && !vendor.writes && !opd_gesture_stats[7]);
    IOHIDEvent invalid(256,7,true,0,0);
    driver.send(&invalid,7);
    assert(invalid.writes==0 && opd_gesture_stats[7]==1);
    IOHIDEvent readonly(3,7,true,1,1);
    readonly.writable=false;
    driver.send(&readonly,7);
    assert(opd_gesture_stats[7]==2);
    printf("PASS native events: %u swipes, %u dispatches, strict 24A446 thresholds, full index byte, reorder, lift, ID reuse, cancel, keys, flags, native fields preserved\n",
           gestures,driver.dispatches+other.dispatches);
}
"""
with tempfile.TemporaryDirectory(prefix="opd-gesture-") as tmp:
    exe = Path(tmp) / "replay"
    subprocess.run(["xcrun", "clang++", "-x", "c++", "-std=c++17", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", package, "-", "-o", exe], input=cpp, text=True, check=True)
    subprocess.run([exe], check=True)

void caiPanelIdentity(char (&text)[37]);
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Keyboard/consumer/digitizer reports through the selected IOHIDDevice interface.
// Source-interface compilation does not qualify a target family's binary ABI.
#if defined(__arm64e__) && !(defined(NATIVE_HID_SOURCE_API) && NATIVE_HID_SOURCE_API)
#error "The original HID ABI path is arm64 iOS 17 only; use the source API build for arm64e."
#endif
#if defined(NATIVE_HID_SOURCE_API) && NATIVE_HID_SOURCE_API
#include <IOKit/hid/IOHIDDevice.h>
#else
#include "OriginalHidDeviceABI.h"
#endif
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSIterator.h>
#include <pexpert/pexpert.h>
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#endif
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
extern "C" void native_hid_input_observed(unsigned,int);
extern "C" void cai_cpu_input_edge(bool);
extern "C" void cai_gpu_input_edge(bool);
extern "C" void native_hid_live_checkpoint(IOService *);
extern "C" bool native_hid_input_requested(void);

extern "C" uint64_t r5TouchBegin();
extern "C" void r5TouchEnd(uint64_t, uint64_t, unsigned, unsigned, uint64_t, uint64_t);
extern "C" void native_touch_set_sink(void (*)(void *), void *) __attribute__((weak_import));
// Optional hardware buttons fed by the board button driver: a mask of report 2 bits, sent on every change.
extern "C" void native_buttons_set_sink(void (*)(void *, uint32_t), void *) __attribute__((weak_import));
// Optional touch digitizer fed by the board touch probe (kits/sheng/TouchProbe.cpp): finger set published with a seqlock.
extern "C" {
extern uint32_t cai_touch_metrics[14];
uint32_t cai_panel_turn=0;
extern volatile uint32_t native_touch_seq, native_touch_count, native_touch_hid_reports;
extern volatile int native_touch_xs[12], native_touch_ys[12], native_touch_ids[12];
}
// Keyboard Application collection ensures the original generic keyboard
// personality can match. Report 2 carries the Consumer buttons, bit 0 Menu (Home),
// bit 1 Power, bit 2 Volume Increment, bit 3 Volume Decrement. Report 1 is an
// ordinary boot keyboard report.
static const unsigned char descriptor[]={
    0x05,0x01,0x09,0x06,0xa1,0x01,0x85,0x01,
    0x05,0x07,0x19,0xe0,0x29,0xe7,0x15,0x00,0x25,0x01,
    0x75,0x01,0x95,0x08,0x81,0x02,
    0x75,0x08,0x95,0x01,0x81,0x03,
    0x19,0x00,0x29,0x65,0x15,0x00,0x25,0x65,
    0x75,0x08,0x95,0x06,0x81,0x00,
    0x85,0x02,0x05,0x0c,0x09,0x40,0x09,0x30,0x09,0xe9,0x09,0xea,0x15,0x00,0x25,0x01,
    0x75,0x01,0x95,0x04,0x81,0x02,
    0x75,0x04,0x95,0x01,0x81,0x03,0xc0
};
// Report 3: ten-finger Touch Screen collection (Tip Switch, Touch Valid, Contact Identifier, X, Y per finger, then Contact Count).
// Touch Valid (0x47) is the finger confidence: IOHIDEventDriver turns a finger transducer whose value is 0 into a hand (palm), which
// multi-finger and system edge gestures ignore, so every finger, down or lifting, sends 1.
// Coordinates are normalised to 0..32767 on both axes by the producer.
#define FINGER_DESC \
    0x09,0x22,0xa1,0x02, 0x09,0x42,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x01,0x81,0x02, 0x09,0x47,0x81,0x02, 0x75,0x06,0x95,0x01,0x81,0x03, \
    0x09,0x51,0x75,0x08,0x95,0x01,0x15,0x00,0x26,0xff,0x00,0x81,0x02, \
    0x05,0x01,0x09,0x30,0x15,0x00,0x26,0xff,0x7f,0x75,0x10,0x95,0x01,0x81,0x02, 0x09,0x31,0x81,0x02, 0x05,0x0d, 0xc0,
static const unsigned char touchDescriptor[]={
    0x05,0x0d,0x09,0x04,0xa1,0x01,0x85,0x03,
    FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC
    FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC
    0x09,0x54,0x75,0x08,0x95,0x01,0x15,0x00,0x26,0xff,0x00,0x81,0x02,0xc0
};
#define TOUCH_FINGERS 10
// Ten six-byte finger collections, then Contact Count. No packed word loads.
struct R5TouchFrame {
    struct Finger {
        uint8_t flags, id, xl, xh, yl, yh;
        bool at(const Finger &other) const {
            return xl==other.xl && xh==other.xh && yl==other.yl && yh==other.yh;
        }
    };
    uint8_t report=3;
    Finger fingers[TOUCH_FINGERS]={};
    uint8_t count=0;

    const Finger *find(uint8_t id) const {
        for (unsigned i=0; i<count; ++i)
            if (fingers[i].id==id) return &fingers[i];
        return nullptr;
    }
    void add(unsigned id, unsigned x, unsigned y) {
        fingers[count++]={3, uint8_t(id), uint8_t(x), uint8_t(x>>8), uint8_t(y), uint8_t(y>>8)};
    }
};
static_assert(TOUCH_FINGERS==10 && sizeof(R5TouchFrame)==62, "touch descriptor mismatch");

// Serialized by the input work loop. Only a successful submit changes active.
// pending indexes that exact snapshot, even when the raw controller repacks slots.
struct R5TouchFlow {
    enum Plan { Idle, Merge, Send, LiftFirst };
    R5TouchFrame active{}, deferred{};
    unsigned pending=0;

    Plan prepare(const R5TouchFrame &next, uint64_t ageNs, R5TouchFrame &wire, unsigned &down) {
        const auto n=active.count;
        unsigned gone=0, lifts=0;
        bool moved=false;
        for (unsigned j=0; j<n; ++j) {
            const auto &old=active.fingers[j];
            const auto *p=next.find(old.id);
            if (!p) { gone|=1u<<j; ++lifts; }
            else if (!p->at(old)) moved=true;
        }
        if (!pending && !gone && n==next.count) {
            if (!moved) {
                deferred.count=0;
                if (!n || ageNs<100000000u) return Idle;
            } else if (n>=2 && ageNs<8333000u && !deferred.count) {
                // The next active poll must send the latest position. If it is
                // a lift instead, use this position for that finger's tip-up.
                deferred=next;
                return Merge;
            }
        }
        // A previously rejected lift must precede reuse of its contact ID.
        // An overfull union is possible only on the non-point (12 ID) path.
        const bool split=(pending & ~gone) || next.count+lifts>TOUCH_FINGERS;
        pending|=gone;
        if (split) {
            for (unsigned j=0; j<n; ++j)
                if (!(pending & (1u<<j))) wire.fingers[wire.count++]=active.fingers[j];
        } else wire=next;
        down=wire.count;
        for (unsigned j=0; j<n; ++j) {
            if (!(pending & (1u<<j))) continue;
            const auto &old=active.fingers[j];
            const auto *last=deferred.find(old.id);
            auto &up=wire.fingers[wire.count++];
            up=last ? *last : old;
            up.flags=2;
        }
        return split ? LiftFirst : Send;
    }

    void commit(const R5TouchFrame &wire, unsigned down) {
        active=wire;
        active.count=uint8_t(down);
        pending=0;
        deferred.count=0;
    }
};

// Edge contacts (int-163). A contact that starts within ~3 mm of a panel edge carries kIOHIDDigitizerEventFromEdgeTip (0x800) in its
// finger events' event mask for its whole life, as Apple's multitouch stack reports it (MultitouchHID). UIKit derives UITouch's edge
// type from that bit alone (_UIEventHIDTouchEdgeTypeForHIDEvent: 0x800/0x1000/0x2000/0x40000 -> 1..4), and every screen-edge
// recognizer of SpringBoard fails at once on edge type 0: int-162 logged edge=0 for touches starting 2 pt above the bottom edge and
// SBHomeGesturePanGestureRecognizer / SBFluidSwitcherScreenEdgePanGestureRecognizer going 0->5, so no home or switcher gesture.
// The original IOHIDEventDriver (IOHIDFamily-2031.120.4) never sets the bit. Its dispatchEvent (IOHIDEventService slot 198, the slot
// 37 of IOHIDFamily's indirect calls use) is wrapped for this device's driver only, in a copy of its vtable; the wrapper adds the bit
// to the finger children of each digitizer collection and calls the original. IOHIDEvent virtuals of that version: getType 18,
// getIntegerValue 23, setIntegerValue 24, getFixedValue 25 (setIntegerValue/getIntegerValue at +0xc0/+0xb8 in the driver's own
// calls); _children at +24 (IOHIDEvent.h; appendChild stores into it and free releases it). _parent is never set (appendChild only
// stores the child, int-163 skipped every finger by comparing it), so each child is an IOHIDEvent by its class instead.
namespace edge {
#if defined(NATIVE_HID_SOURCE_API) && NATIVE_HID_SOURCE_API && !__has_feature(ptrauth_calls)
// Source-only bring-up without pointer authentication emits ordinary digitizer reports: a copied vtable of another family's ABI is never used.
extern "C" {volatile uint32_t native_touch_hid_multi[3];}
extern "C" {volatile uint32_t native_touch_edge_stats[4];} // installed stays zero
static void install(IORegistryEntry *) {}
#else
enum {kSlots=256,kDispatch=198,kGetType=18,kGetInteger=23,kSetInteger=24,kGetFixed=25,kContacts=256};
enum : uint32_t {kDigitizer=11,kX=0xB0000,kY=0xB0001,kIndex=0xB0005,kMask=0xB0007,kTouch=0xB0009,kMaskTouch=2,kFromEdgeTip=0x800};
// 48 panel pixels of 3048 x 2032 (the sweet reference uses 48 px), in the driver's normalised IOFixed coordinates.
static const int32_t kEdgeX=48*65536/3048,kEdgeY=48*65536/2032;
#if __has_feature(ptrauth_calls)
static void (*originalDispatch)(IOService *,OSObject *,IOOptionBits);
#else
static uintptr_t originalDispatch;
#endif
static bool fromEdge[kContacts];
extern "C" {volatile uint32_t native_touch_edge_stats[4];}   // [0] installed, [1] contacts begun, [2] of them at an edge, [3] skipped events
// [0] reports with two or more fingers down, [1] the most fingers down in one report, [2] tip-up entries sent for vanished fingers
extern "C" {volatile uint32_t native_touch_hid_multi[3];}
#if __has_feature(ptrauth_calls)
// arm64e (iPadOS 27): an object's vtable pointer is signed with the DA key (address of the object, discriminator 0xcda1 of OSMetaClassBase),
// each slot with the IA key (address of the slot, the discriminator of the virtual function). IOHIDFamily-2238.120.5 keeps the slot numbers
// above; the discriminators are those of 24A446's vtables.
enum : uint16_t {kDivDispatch=0x1134,kDivGetType=0x8758,kDivGetInteger=0x02c5,kDivSetInteger=0x130e,kDivGetFixed=0xf637,kVptrDiscriminator=0xcda1};
static void **vtableOf(void *object) {
    return reinterpret_cast<void **>(ptrauth_auth_data(*reinterpret_cast<void **>(object),ptrauth_key_process_independent_data,
        ptrauth_blend_discriminator(object,kVptrDiscriminator)));
}
template <typename R,typename... A> static R call(void *object,unsigned slot,uint16_t diversity,A... args) {
    void **entry=vtableOf(object)+slot;
    void *function=ptrauth_auth_and_resign(*entry,ptrauth_key_function_pointer,ptrauth_blend_discriminator(entry,diversity),
        ptrauth_key_function_pointer,0);
    return reinterpret_cast<R (*)(void *,A...)>(function)(object,args...);
}
#else
template <typename R,typename... A> static R call(void *object,unsigned slot,uint16_t,A... args) {
    return reinterpret_cast<R (*)(void *,A...)>((*reinterpret_cast<uintptr_t **>(object))[slot])(object,args...);
}
enum : uint16_t {kDivDispatch=0,kDivGetType=0,kDivGetInteger=0,kDivSetInteger=0,kDivGetFixed=0};
#endif
// One finger event; true when it now carries the bit.
static bool mark(void *child) {
    if(call<uint32_t,IOOptionBits>(child,kGetType,kDivGetType,0)!=kDigitizer)return false;   // the scan-time vendor child
    const uint32_t index=(uint32_t)call<int32_t,uint32_t,IOOptionBits>(child,kGetInteger,kDivGetInteger,kIndex,0);
    if(index>=kContacts) {native_touch_edge_stats[3]=native_touch_edge_stats[3]+1;return false;}
    const uint32_t mask=(uint32_t)call<int32_t,uint32_t,IOOptionBits>(child,kGetInteger,kDivGetInteger,kMask,0);
    const bool touch=call<int32_t,uint32_t,IOOptionBits>(child,kGetInteger,kDivGetInteger,kTouch,0)!=0;
    if((mask&kMaskTouch) && touch) {   // the contact begins: its position now decides
        const int32_t x=call<int32_t,uint32_t,IOOptionBits>(child,kGetFixed,kDivGetFixed,kX,0),y=call<int32_t,uint32_t,IOOptionBits>(child,kGetFixed,kDivGetFixed,kY,0);
        fromEdge[index]=x<kEdgeX || x>65536-kEdgeX || y<kEdgeY || y>65536-kEdgeY;
        native_touch_edge_stats[1]=native_touch_edge_stats[1]+1;
        if(fromEdge[index])native_touch_edge_stats[2]=native_touch_edge_stats[2]+1;
    }
    const bool edged=fromEdge[index];
    if(edged)call<void,uint32_t,int32_t,IOOptionBits>(child,kSetInteger,kDivSetInteger,kMask,(int32_t)(mask|kFromEdgeTip),0);
    if(!touch && (mask&kMaskTouch))fromEdge[index]=false;   // the lift keeps the bit; the next contact with this index starts fresh
    return edged;
}
static void dispatch(IOService *self,OSObject *event,IOOptionBits options) {
    if(event && call<uint32_t,IOOptionBits>(event,kGetType,kDivGetType,0)==kDigitizer) {
        OSArray *children=*reinterpret_cast<OSArray **>(reinterpret_cast<uint8_t *>(event)+24);
        if(children && OSDynamicCast(OSArray,children) && children->getCount()) {
            // A collection (the driver's touch-screen dispatch): its mask is the union of its fingers', so it takes the bit as well.
            bool any=false;
            for(unsigned i=0;i<children->getCount();++i) {
                OSObject *child=children->getObject(i);
                if(child && child->metaCast("IOHIDEvent"))any|=mark(child);
                else native_touch_edge_stats[3]=native_touch_edge_stats[3]+1;
            }
            if(any) {
                const uint32_t mask=(uint32_t)call<int32_t,uint32_t,IOOptionBits>(event,kGetInteger,kDivGetInteger,kMask,0);
                call<void,uint32_t,int32_t,IOOptionBits>(event,kSetInteger,kDivSetInteger,kMask,(int32_t)(mask|kFromEdgeTip),0);
            }
        } else if(!children) mark(event);   // one transducer dispatched on its own
    }
#if __has_feature(ptrauth_calls)
    originalDispatch(self,event,options);
#else
    reinterpret_cast<void (*)(IOService *,OSObject *,IOOptionBits)>(originalDispatch)(self,event,options);
#endif
}
// This device's own event driver gets the wrapped copy; any other driver keeps the original table.
#if __has_feature(ptrauth_calls)
// The copy's slots are signed for their new addresses, each with its own discriminator. Those are Apple's: the diversity of each slot's
// authenticated fixup in 24A446's kernelcache (IOHIDEventDriver's vtable, 220 slots, IOHIDFamily-2238.120.5; ipsw kernel cpp --methods).
// They are not searched for: a kernel pointer's PAC has about 24 bits, so among 65536 discriminators a slot often has a second one whose
// signature for the old address is the same, and the first match found was then wrong for the copy (slot 214, 0xcca1: a PAC failure in
// IOHIDFamily and dead touch, untagged-31ec7a92ba). Every slot is checked against the original table before the copy is used; a table that
// is not this one (another OS build) is left alone. [0] the outcome (1 another class, 2 a slot that did not check out, 3 installed), [1]
// the number of slots copied (0 = not installed), [2] the first slot that did not check out (kSlots: none).
extern "C" {volatile uint32_t native_touch_edge_install[3];}
static const uint16_t kSlotDiversity[]={
    0x3771,0x56b7,0xbaa2,0x3607,0x2e4a,0x3a87,0x89a9,0xfffc,0xfc74,0x5635,0xbe60,0x32e5,
    0x9209,0x4a6a,0xedc5,0x5c68,0x6a10,0x7a2a,0xaf75,0x137e,0x0655,0x43aa,0x12e9,0x4578,
    0x4275,0xff53,0x1814,0x122e,0x13f6,0x1d35,0xacb1,0x7eb0,0x1262,0x82eb,0x164e,0x37a5,
    0xb659,0x6c51,0xa20f,0xb3b6,0x6bcb,0x5a20,0x5062,0x00d7,0x7c85,0x8a26,0x3539,0x688b,
    0x1e60,0x1955,0x0689,0xc256,0xa383,0xf021,0x1f0a,0xb4bb,0x8ffc,0xb5b9,0x8764,0x5d96,
    0x80d9,0x0c9c,0x5d0a,0xcbcc,0x617d,0x848a,0x2312,0x3540,0xc257,0x3025,0x9fc2,0x5038,
    0xc666,0x6cc3,0x550c,0xa19a,0xa51b,0x4577,0x573c,0x1a4e,0x6c3d,0xb049,0xc4b2,0xc90d,
    0x7d59,0x4897,0x3c68,0xb085,0x4529,0x639f,0xccfb,0x55eb,0xe933,0xaec3,0x5ec5,0x5219,
    0xc6b2,0x8a43,0x4a20,0xd9f2,0x981a,0xa27f,0xc4f9,0x6b87,0x60a1,0x7e78,0x36aa,0x86ef,
    0x9be9,0x7318,0x93b7,0x638e,0x61a6,0x9175,0x136b,0xdb58,0x4a31,0x0988,0x5393,0xabe0,
    0x0ad9,0x6c99,0xd52d,0xe213,0x308f,0xd78d,0x3a1d,0xa390,0x240b,0x1b89,0x8d3c,0x2652,
    0x7f14,0x0759,0x63c4,0x800f,0x9cc2,0x02ac,0x785f,0xcc6b,0x82cd,0x808e,0x37ce,0xa4c7,
    0xe8de,0xa343,0x4bc0,0xf8a6,0xac7f,0x7974,0xea1b,0x4b35,0x9eb4,0x595a,0x5b2b,0x699e,
    0x2b52,0xf40e,0x0ddb,0x0f88,0x8700,0x36c3,0x058e,0xf16e,0x3a71,0xda1e,0x10b6,0x8654,
    0x96c3,0x4cb5,0x19b8,0x6518,0x5717,0xd2bf,0x09fa,0xad91,0xd335,0x4902,0xae57,0xaad9,
    0x5299,0xe604,0x8660,0x0189,0xc3de,0x41f6,0x5c1e,0xb54e,0xef25,0x4bdd,0xefa8,0x9835,
    0xae71,0x67cf,0xa85e,0x7b4f,0x4abb,0xc0d0,0x1134,0x7eca,0xf128,0xc748,0xa49a,0xde1d,
    0x90ba,0xea29,0xce88,0xc62d,0x0078,0x0dce,0x454b,0xc58b,0xe23b,0x2684,0xcca1,0xfe11,
    0x69fc,0xaaca,0x6518,0x7547,
};
static constexpr unsigned kDriverSlots=sizeof(kSlotDiversity)/sizeof(kSlotDiversity[0]);
static_assert(kDriverSlots>kDispatch && kDriverSlots<=kSlots,"the dispatch slot lies in the table");
static void install(IORegistryEntry *driver) {
    if(originalDispatch || !driver)return;
    if(kSlotDiversity[kDispatch]!=kDivDispatch)return;
    // The table fits these classes only, each checked in 24A446's kernelcache to have exactly these 220 slots with these discriminators:
    // IOHIDEventDriver, and AppleUserHIDEventService, its subclass that drives this device (the user-space HID driver's service). Any
    // other subclass may have slots past the table, which a copy of this size would lose.
    const OSMetaClass *meta=driver->getMetaClass();
    const char *name=meta?meta->getClassName():nullptr;
    if(!name || (strcmp(name,"IOHIDEventDriver") && strcmp(name,"AppleUserHIDEventService"))) {native_touch_edge_install[0]=1;return;}
    void **table=vtableOf(driver);
    void **copy=static_cast<void **>(IOMalloc(kDriverSlots*sizeof(void *)));
    if(!copy)return;
    unsigned copied=0;
    native_touch_edge_install[2]=kSlots;
    for(unsigned i=0;i<kDriverSlots;++i) {
        void *entry=table[i];
        void *function=entry?ptrauth_strip(entry,ptrauth_key_function_pointer):nullptr;
        if(!entry || ptrauth_sign_unauthenticated(function,ptrauth_key_function_pointer,
               ptrauth_blend_discriminator(&table[i],kSlotDiversity[i]))!=entry) {
            native_touch_edge_install[2]=i;copied=0;break;
        }
        if(i==kDispatch) {
            originalDispatch=reinterpret_cast<void (*)(IOService *,OSObject *,IOOptionBits)>(
                ptrauth_sign_unauthenticated(function,ptrauth_key_function_pointer,0));
            function=ptrauth_strip(reinterpret_cast<void *>(&dispatch),ptrauth_key_function_pointer);
        }
        copy[i]=ptrauth_sign_unauthenticated(function,ptrauth_key_function_pointer,ptrauth_blend_discriminator(&copy[i],kSlotDiversity[i]));
        copied=i+1;
    }
    native_touch_edge_install[1]=copied;
    if(copied!=kDriverSlots || !originalDispatch) {
        native_touch_edge_install[0]=2;originalDispatch=nullptr;IOFree(copy,kDriverSlots*sizeof(void *));return;
    }
    native_touch_edge_install[0]=3;
    __asm__ volatile("dmb ish":::"memory");
    *reinterpret_cast<void **>(driver)=ptrauth_sign_unauthenticated(copy,ptrauth_key_process_independent_data,
        ptrauth_blend_discriminator(driver,kVptrDiscriminator));
    native_touch_edge_stats[0]=1;
}
#else
static void install(IORegistryEntry *driver) {
    if(originalDispatch || !driver)return;
    uintptr_t *table=*reinterpret_cast<uintptr_t **>(driver);
    uintptr_t *copy=static_cast<uintptr_t *>(IOMalloc(kSlots*sizeof(uintptr_t)));
    if(!copy)return;
    memcpy(copy,table,kSlots*sizeof(uintptr_t));
    originalDispatch=copy[kDispatch];copy[kDispatch]=(uintptr_t)&dispatch;
    __asm__ volatile("dmb ish":::"memory");
    *reinterpret_cast<uintptr_t **>(driver)=copy;
    native_touch_edge_stats[0]=1;
}
#endif
#endif
}  // namespace edge
// Copyright (c) 2026, NativeHidInput contributors. License in v456/ref/LICENSE.
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <kern/clock.h>
// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <stdint.h>
#include <stdint.h>

// For report 5 only. Raw accelerometer, gyro and digitizer axes do not
// depend on the UI orientation. Magnitudes are in milli-g.
// Only a fresh, stable, face-up pose during the initial UI bring-up is
// eligible. No timers. The existing sensor delivery loop owns this state.
struct ColdPose {
    uint64_t began=0, hold=0;
    uint32_t epoch=0;
    bool ended=false;
    void end() {ended=true;}
    static bool fresh(uint64_t stamp, uint64_t now, uint64_t ageNs) {
        return stamp && stamp<=now && ageNs<=125000000ull;
    }
    unsigned select(unsigned pose,uint64_t ns,uint32_t generation,uint32_t latches,
                    bool upright,bool resumed) {
        if(!began){began=ns;epoch=generation;}
        if(upright || (pose && pose<=4) || pose==6 || resumed || epoch!=generation ||
           ns<began || ns-began>=90000000000ull) end();
        if(ended || pose!=5)return pose;
        // Wait for the first compositor latches, not the logo. One edge,
        // then hold through AssistiveTouch startup, never pulse a held bit.
        if(!hold && ns-began>=15000000000ull && latches>=128u)hold=ns;
        if(!hold)return pose;
        if(ns-hold>=24000000000ull){end();return pose;}
        return 1;
    }
};

extern "C" uint32_t opd2404_direct_latches;
struct OpdOrientation {
    uint64_t first = 0, previous = 0, since = 0;
    unsigned last = 0, candidate = 0, samples = 0;
    bool seenUpright = false, bootstrap = false;
    bool asleep = false, resumePending = false;
    uint32_t generation = 0;

    static unsigned classify(uint64_t v) {
        const int x=int16_t(v), y=int16_t(v >> 16), z=int16_t(v >> 32);
        const int ax=x<0?-x:x, ay=y<0?-y:y, az=z<0?-z:z;
        const int64_t norm=int64_t(x)*x+int64_t(y)*y+int64_t(z)*z;
        if (norm < 750*750 || norm > 1250*1250) return 0;
        // Use the dominant in-plane axis on a tilted stand. Requiring
        // that it also beat Z by 300 mg ignored many stable inclines.
        if (ax>=550 && ax>=ay+180 && az<900) return x<0?3:4;
        if (ay>=550 && ay>=ax+180 && az<900) return y<0?1:2;
        if (az>=850 && ax<=400 && ay<=400) return z<0?5:6;
        return 0;
    }
    unsigned next(uint64_t sample,uint64_t now,uint64_t second, bool sleeping=false,
                  uint32_t wakeGeneration=0, bool seedFlat=true) {
        if (!second || (previous && now<=previous)) return 0;
        const bool wake = (asleep && !sleeping) || (previous && wakeGeneration!=generation);
        if (wake || (previous && now-previous > second/4))
            resumePending=true;
        asleep=sleeping;
        generation=wakeGeneration;
        if (!first) first=now;
        const unsigned code=classify(sample);
        if (wake || code!=candidate || now-previous>second/8) {
            candidate=code;
            since=now;
            samples=0;
        }
        previous=now;
        if (!code) return 0;
        if (samples<32) ++samples;
        if (samples<4 || now-since<second/16) return 0;
        if (code<=4) seenUpright=true;
        // Only seed a face-up, stationary boot. Never force portrait
        // after an actual upright reading or when the tablet is face down.
        bootstrap=seedFlat && code==5 && !seenUpright && (now-first)/second < 90;
        if (bootstrap && now-since < second/2) return 0;
        last=bootstrap?1:code;
        return last;
    }
    // A held bit does not generate a new 0->1 event. Re-arm once on wake
    // or after a gap, only after a fresh stable upright sample is available.
    bool resumeEdge() const { return !asleep && resumePending && last>=1 && last<=4; }
    void sent() { if (!asleep && last>=1 && last<=4) resumePending=false; }
};

// CoreMotion 24A446: CLSensorFusion{,9Axis}Mekf::feedGyroData
// multiplies HID degrees/s by pi/180. Only report 6 crosses that boundary.
// Round symmetrically. 32-bit axes preserve precision across the IMU range.
static inline int32_t r3MilliDps(int32_t mrad) {
    const int64_t n=int64_t(mrad)*57295780;
    const int64_t v=(n+(n<0?-500000:500000))/1000000;
    return int32_t(v>4096000?4096000:v< -4096000?-4096000:v);
}
static inline void r3GyroPayload(const int32_t *xyz, unsigned char *dst) {
    for(unsigned i=0;i<3;++i) {
        const uint32_t u=static_cast<uint32_t>(r3MilliDps(xyz[i]));
        for(unsigned j=0;j<4;++j) dst[4*i+j]=static_cast<unsigned char>(u>>(8*j));
    }
}
namespace CaiMotion {
inline int16_t scale(int32_t raw,bool gyro){
    // The packed path now serves only acceleration and device orientation.
    int64_t v=gyro?raw:-(int64_t(raw)*100000/980665);
    return int16_t(v>32767?32767:v< -32768?-32768:v);
}
inline uint64_t pack(const int32_t *v,bool gyro,uint32_t sequence) {
    uint64_t w=uint64_t(sequence)<<48;
    for(unsigned i=0;i<3;++i)w|=uint64_t(uint16_t(scale(v[i],gyro)))<<(16*i);
    return w;
}
}
// Only change report 5. The digitizer, raw IMU axes and scanout stay in their
// existing coordinate spaces. Timestamp units in the report remain mach ticks.
extern "C" bool opd2404_gop_asleep(void);
extern "C" uint32_t cai_pose_epoch(void);
// Unified structured observability macros for Stages 1-4.
// One-click disable after live hardware signoff:
//   1. Compile-time: set `#define UNIXNU_FIX_DEBUG_LOG 0` below to strip all
//      normal state-transition logs while keeping FALLBACK / error logs.
//   2. Boot-time: append `unixnu-fix-log=0` to `unixnu.toml` `args` to silence
//      normal `[UniXNU-FIX]` transition logs without recompiling.
#ifndef UNIXNU_FIX_DEBUG_LOG
#define UNIXNU_FIX_DEBUG_LOG 1
#endif

__attribute__((unused)) static inline bool unixnu_fix_log_enabled(void) {
#if UNIXNU_FIX_DEBUG_LOG
    static int sCached = -1;
    int cur = __atomic_load_n(&sCached, __ATOMIC_RELAXED);
    if (cur < 0) {
        unsigned flag = 1u;
        PE_parse_boot_argn("unixnu-fix-log", &flag, sizeof(flag));
        cur = (flag != 0u) ? 1 : 0;
        __atomic_store_n(&sCached, cur, __ATOMIC_RELAXED);
    }
    return cur != 0;
#else
    return false;
#endif
}

#define UNIXNU_FIX_LOG(stage_str, mod_str, fmt, ...) \
    do { \
        if (unixnu_fix_log_enabled()) { \
            IOLog("[UniXNU-FIX][" stage_str "][" mod_str "] " fmt "\n", ##__VA_ARGS__); \
        } \
    } while (0)

#define UNIXNU_FIX_FALLBACK(stage_str, mod_str, site_str, fmt, ...) \
    do { \
        IOLog("[UniXNU-FIX][" stage_str "][" mod_str "] FALLBACK " site_str " " fmt "\n", ##__VA_ARGS__); \
    } while (0)

// Pure-integer (zero FP/NEON instructions!) IEEE-754 encoder, fixed-point 9-axis
// tilt + compass quaternion fallback, and 24A446 CoreMotion SPU/AOP HID packet
// builders for {0xFF0C, 5} (60B v4), {0xFF0C, 7} (60B v4), {0xFF0C, 4} (108B v2),
// and {0xFF0C, 8} (108B v2 AOP Compass).

#include <stdint.h>
#include <string.h>

namespace OpdSensorFusion {

__attribute__((unused)) static inline uint32_t clz64(uint64_t x) {
    return x ? static_cast<uint32_t>(__builtin_clzll(x)) : 64u;
}

// Convert signed integer ratio (num / denom) into exact IEEE-754 binary32 bits
// using pure 64-bit shift-and-subtract arithmetic (zero FP/NEON, zero __uint128_t / ___udivti3).
__attribute__((unused)) static inline uint32_t ratioToFloat32Bits(int64_t num, uint64_t denom) {
    if (num == 0 || denom == 0) return 0u;
    const uint32_t sign = (num < 0) ? 0x80000000u : 0u;
    uint64_t u = (num < 0) ? (0ull - static_cast<uint64_t>(num)) : static_cast<uint64_t>(num);

    int exp2 = 0;
    uint64_t stickyInit = 0;
    const uint32_t lu = clz64(u);
    if (lu > 2u) {
        u <<= (lu - 2u);
        exp2 -= static_cast<int>(lu - 2u);
    } else if (lu < 2u) {
        const uint32_t shr = 2u - lu;
        stickyInit = (u & ((1ull << shr) - 1ull)) ? 1ull : 0ull;
        u >>= shr;
        exp2 += static_cast<int>(shr);
    }

    const uint32_t ld = clz64(denom);
    if (ld > 2u) {
        denom <<= (ld - 2u);
        exp2 += static_cast<int>(ld - 2u);
    } else if (ld < 2u) {
        const uint32_t dshr = 2u - ld;
        denom >>= dshr;
        exp2 -= static_cast<int>(dshr);
    }
    if (denom == 0) return sign;

    if (u < denom) {
        u <<= 1;
        --exp2;
    }

    uint64_t q = 0;
    for (unsigned bit = 0; bit < 25u; ++bit) {
        q <<= 1;
        if (u >= denom) {
            u -= denom;
            q |= 1ull;
        }
        u <<= 1;
    }
    const uint64_t roundBit = q & 1ull;
    q >>= 1;
    if (roundBit && (u != 0 || stickyInit != 0 || (q & 1ull))) {
        ++q;
        if (q >= (1ull << 24)) {
            q >>= 1;
            ++exp2;
        }
    }
    const int biased = exp2 + 127;
    if (biased <= 0) return sign;
    if (biased >= 255) return sign | 0x7f800000u;
    return sign | (static_cast<uint32_t>(biased) << 23) | static_cast<uint32_t>(q & 0x7fffffu);
}

// Convert milli-units (val / 1000.0f) to IEEE-754 float32 bits.
__attribute__((unused)) static inline uint32_t milliToFloat32Bits(int32_t milli) {
    return ratioToFloat32Bits(milli, 1000ull);
}

// Convert SEE accel (milli-m/s^2) to Apple gravity g (-raw / 9806.65f) in float32 bits.
__attribute__((unused)) static inline uint32_t seeAccelToGBits(int32_t milliMs2) {
    return ratioToFloat32Bits(-static_cast<int64_t>(milliMs2) * 100ll, 980665ull);
}

// Convert Q30 fixed-point value (val / 2^30) to IEEE-754 float32 bits.
__attribute__((unused)) static inline uint32_t q30ToFloat32Bits(int32_t q30) {
    return ratioToFloat32Bits(q30, 1ull << 30);
}

// Convert nanoseconds to IEEE-754 binary64 seconds (ns * 1e-9) using pure 64-bit shift-and-subtract.
__attribute__((unused)) static inline uint64_t nsToFloat64SecBits(uint64_t ns) {
    if (ns == 0) return 0ull;
    uint64_t u = ns;
    uint64_t denom = 1000000000ull;
    int exp2 = 0;
    uint64_t stickyInit = 0;

    const uint32_t lu = clz64(u);
    if (lu > 2u) {
        u <<= (lu - 2u);
        exp2 -= static_cast<int>(lu - 2u);
    } else if (lu < 2u) {
        const uint32_t shr = 2u - lu;
        stickyInit = (u & ((1ull << shr) - 1ull)) ? 1ull : 0ull;
        u >>= shr;
        exp2 += static_cast<int>(shr);
    }

    const uint32_t ld = clz64(denom);
    denom <<= (ld - 2u);
    exp2 += static_cast<int>(ld - 2u);

    if (u < denom) {
        u <<= 1;
        --exp2;
    }

    uint64_t q = 0;
    for (unsigned bit = 0; bit < 54u; ++bit) {
        q <<= 1;
        if (u >= denom) {
            u -= denom;
            q |= 1ull;
        }
        u <<= 1;
    }
    const uint64_t roundBit = q & 1ull;
    q >>= 1;
    if (roundBit && (u != 0 || stickyInit != 0 || (q & 1ull))) {
        ++q;
        if (q >= (1ull << 53)) {
            q >>= 1;
            ++exp2;
        }
    }
    const int biased = exp2 + 1023;
    if (biased <= 0) return 0ull;
    if (biased >= 2047) return 0x7ff0000000000000ull;
    return (static_cast<uint64_t>(biased) << 52) | (q & 0xfffffffffffffull);
}

// Integer square root of uint64_t -> uint32_t.
__attribute__((unused)) static inline uint32_t isqrt64(uint64_t n) {
    if (n == 0) return 0u;
    uint64_t x = 1ull << ((64u - clz64(n) + 1u) >> 1);
    for (unsigned i = 0; i < 7; ++i) {
        uint64_t nx = (x + n / x) >> 1;
        if (nx >= x) break;
        x = nx;
    }
    return static_cast<uint32_t>(x);
}

// Pure-integer fallback ENU quaternion (qx, qy, qz, qw in float32 bits) from
// SEE accel (milli-m/s^2, proper acceleration +Up) and SEE mag (milli-uT, North)
// when SEE "game_rv" / "rotv" SUID has not yet produced a hardware quaternion.
__attribute__((unused)) static inline void fallbackQuaternionBits(
    const int32_t accelMilli[3],
    const int32_t magMilli[3],
    bool useMag,
    uint32_t outQuatBits[4])
{
    // Up vector in body frame: SEE proper acceleration points along +Up!
    int64_t ux = accelMilli[0], uy = accelMilli[1], uz = accelMilli[2];
    const uint64_t uNorm2 = static_cast<uint64_t>(ux * ux + uy * uy + uz * uz);
    const uint32_t uNorm = isqrt64(uNorm2);
    if (uNorm < 1000u) {
        // Free-fall / uninitialized: identity quaternion (0, 0, 0, 1.0f)
        outQuatBits[0] = 0u;
        outQuatBits[1] = 0u;
        outQuatBits[2] = 0u;
        outQuatBits[3] = 0x3f800000u;
        return;
    }
    // Normalize U to Q15 [-32768, 32768]
    const int64_t uz15 = (uz * 32768ll) / static_cast<int64_t>(uNorm);
    const int64_t ux15 = (ux * 32768ll) / static_cast<int64_t>(uNorm);
    const int64_t uy15 = (uy * 32768ll) / static_cast<int64_t>(uNorm);

    if (!useMag) {
        // Shortest-arc tilt quaternion rotating body +Z (0,0,1) to Up (ux,uy,uz) in ENU:
        // R_body_to_enu has third row = (ux, uy, uz). Half-angle q from (0,0,1) -> U:
        // unnormalized q = (-uy, ux, 0, 1 + uz) in Q15.
        int64_t qx = -uy15;
        int64_t qy = ux15;
        int64_t qz = 0;
        int64_t qw = 32768ll + uz15;
        if (qw < 64) {
            // Near 180 deg face-down: 180 deg around X axis
            qx = 32768ll; qy = 0; qz = 0; qw = 0;
        }
        const uint32_t qn = isqrt64(static_cast<uint64_t>(qx * qx + qy * qy + qz * qz + qw * qw));
        outQuatBits[0] = ratioToFloat32Bits(qx, qn);
        outQuatBits[1] = ratioToFloat32Bits(qy, qn);
        outQuatBits[2] = ratioToFloat32Bits(qz, qn);
        outQuatBits[3] = ratioToFloat32Bits(qw, qn);
        return;
    }

    // Orthonormal ENU basis rows expressed in body frame (Q15):
    // East = normalize(Mag x Up), North = Up x East, Up = (ux15, uy15, uz15).
    const int64_t mx = magMilli[0] / 16, my = magMilli[1] / 16, mz = magMilli[2] / 16;
    int64_t ex = (my * uz15 - mz * uy15) >> 10;
    int64_t ey = (mz * ux15 - mx * uz15) >> 10;
    int64_t ez = (mx * uy15 - my * ux15) >> 10;
    const uint32_t eNorm = isqrt64(static_cast<uint64_t>(ex * ex + ey * ey + ez * ez));
    if (eNorm < 64u) {
        fallbackQuaternionBits(accelMilli, magMilli, false, outQuatBits);
        return;
    }
    const int64_t ex15 = (ex * 32768ll) / static_cast<int64_t>(eNorm);
    const int64_t ey15 = (ey * 32768ll) / static_cast<int64_t>(eNorm);
    const int64_t ez15 = (ez * 32768ll) / static_cast<int64_t>(eNorm);

    const int64_t nx15 = (uy15 * ez15 - uz15 * ey15) >> 15;
    const int64_t ny15 = (uz15 * ex15 - ux15 * ez15) >> 15;
    const int64_t nz15 = (ux15 * ey15 - uy15 * ex15) >> 15;

    // R = R_body_to_enu (rows = East, North, Up):
    // R00=ex15, R01=ey15, R02=ez15
    // R10=nx15, R11=ny15, R12=nz15
    // R20=ux15, R21=uy15, R22=uz15
    // Shepperd's method (Q15, 1.0 = 32768):
    const int64_t tr = ex15 + ny15 + uz15;
    int64_t qx = 0, qy = 0, qz = 0, qw = 0;
    if (tr > 0) {
        const int64_t s = isqrt64(static_cast<uint64_t>((tr + 32768ll) << 15)) * 2ll; // 4*qw in Q15
        qw = s >> 2;
        qx = ((uy15 - nz15) << 15) / (s ? s : 1);
        qy = ((ez15 - ux15) << 15) / (s ? s : 1);
        qz = ((nx15 - ey15) << 15) / (s ? s : 1);
    } else if (ex15 >= ny15 && ex15 >= uz15) {
        const int64_t t = 32768ll + ex15 - ny15 - uz15;
        const int64_t s = isqrt64(static_cast<uint64_t>((t > 0 ? t : 1) << 15)) * 2ll; // 4*qx in Q15
        qx = s >> 2;
        qw = ((uy15 - nz15) << 15) / (s ? s : 1);
        qy = ((ey15 + nx15) << 15) / (s ? s : 1);
        qz = ((ez15 + ux15) << 15) / (s ? s : 1);
    } else if (ny15 >= uz15) {
        const int64_t t = 32768ll + ny15 - ex15 - uz15;
        const int64_t s = isqrt64(static_cast<uint64_t>((t > 0 ? t : 1) << 15)) * 2ll; // 4*qy in Q15
        qy = s >> 2;
        qw = ((ez15 - ux15) << 15) / (s ? s : 1);
        qx = ((ey15 + nx15) << 15) / (s ? s : 1);
        qz = ((nz15 + uy15) << 15) / (s ? s : 1);
    } else {
        const int64_t t = 32768ll + uz15 - ex15 - ny15;
        const int64_t s = isqrt64(static_cast<uint64_t>((t > 0 ? t : 1) << 15)) * 2ll; // 4*qz in Q15
        qz = s >> 2;
        qw = ((nx15 - ey15) << 15) / (s ? s : 1);
        qx = ((ez15 + ux15) << 15) / (s ? s : 1);
        qy = ((nz15 + uy15) << 15) / (s ? s : 1);
    }
    if (qw < 0) { qx = -qx; qy = -qy; qz = -qz; qw = -qw; }
    const uint32_t qn = isqrt64(static_cast<uint64_t>(qx * qx + qy * qy + qz * qz + qw * qw));
    if (qn == 0) {
        outQuatBits[0] = outQuatBits[1] = outQuatBits[2] = 0u;
        outQuatBits[3] = 0x3f800000u;
        return;
    }
    outQuatBits[0] = ratioToFloat32Bits(qx, qn);
    outQuatBits[1] = ratioToFloat32Bits(qy, qn);
    outQuatBits[2] = ratioToFloat32Bits(qz, qn);
    outQuatBits[3] = ratioToFloat32Bits(qw, qn);
}

__attribute__((unused)) static inline void putLe32(uint8_t *dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>(v);
    dst[1] = static_cast<uint8_t>(v >> 8);
    dst[2] = static_cast<uint8_t>(v >> 16);
    dst[3] = static_cast<uint8_t>(v >> 24);
}

__attribute__((unused)) static inline void putLe64(uint8_t *dst, uint64_t v) {
    putLe32(dst, static_cast<uint32_t>(v));
    putLe32(dst + 4, static_cast<uint32_t>(v >> 32));
}

// Build 61-byte HID report (ReportID + 60-byte SPU v4 payload) for {0xFF0C, 5} & {0xFF0C, 7}.
__attribute__((unused)) static inline void buildSpuV4Report60(
    uint8_t reportId,
    uint64_t seq,
    const uint32_t quatBits[4],
    const uint32_t accelGBits[3],
    const uint32_t gyroRadBits[3],
    uint64_t timestampNs,
    uint8_t out[61])
{
    memset(out, 0, 61);
    out[0] = reportId;
    uint8_t *p = out + 1;
    p[0] = 0x04u; // version 4 (60 bytes)
    putLe64(p + 0x04, seq);
    for (unsigned i = 0; i < 4; ++i) putLe32(p + 0x0c + 4 * i, quatBits[i]);
    for (unsigned i = 0; i < 3; ++i) putLe32(p + 0x1c + 4 * i, accelGBits[i]);
    for (unsigned i = 0; i < 3; ++i) putLe32(p + 0x28 + 4 * i, gyroRadBits[i]);
    putLe64(p + 0x34, nsToFloat64SecBits(timestampNs));
}

// Build 109-byte HID report (ReportID + 108-byte SPU/AOP v2 payload) for:
//   - {0xFF0C, 4} (9-axis DeviceMotion, isAopCompass = false -> +0x44 = headingAccuracyDeg)
//   - {0xFF0C, 8} (AOP Compass,         isAopCompass = true  -> +0x44 = dtSec ~ 0.02f)
__attribute__((unused)) static inline void buildSpuV2Report108(
    uint8_t reportId,
    bool isAopCompass,
    int8_t magCalAccuracy, // -1=uncal, 0=low, 1=med, 2=high
    uint64_t seq,
    const uint32_t magUtBits[3],
    const uint32_t magBiasUtBits[3],
    const uint32_t quatBits[4],
    const uint32_t accelGBits[3],
    const uint32_t gyroRadBits[3],
    uint32_t headingAccDegBits,
    uint32_t dtSecBits,
    uint64_t timestampNs,
    uint64_t machTicks,
    uint8_t out[109])
{
    memset(out, 0, 109);
    out[0] = reportId;
    uint8_t *p = out + 1;
    p[0] = 0x02u; // version 2 (108 bytes)
    p[1] = static_cast<uint8_t>(magCalAccuracy);
    putLe64(p + 0x04, seq);
    putLe32(p + 0x0c, 0x3f800000u); // confidence = 1.0f
    // CoreMotion computes calMag = rawMag[0x10..0x1b] - bias[0x4c..0x57].
    // SEE "mag" outputs factory+dynamically calibrated magnetic field uT, so we pass
    // calibrated mag in 0x10..0x1b and {0,0,0} in 0x4c..0x57 (preserving exact calMag
    // without requiring float addition in kernel; raw bias is tracked separately if needed).
    (void)magBiasUtBits;
    for (unsigned i = 0; i < 3; ++i) putLe32(p + 0x10 + 4 * i, magUtBits[i]);
    for (unsigned i = 0; i < 4; ++i) putLe32(p + 0x1c + 4 * i, quatBits[i]);
    for (unsigned i = 0; i < 3; ++i) putLe32(p + 0x2c + 4 * i, accelGBits[i]);
    for (unsigned i = 0; i < 3; ++i) putLe32(p + 0x38 + 4 * i, gyroRadBits[i]);
    putLe32(p + 0x44, isAopCompass ? dtSecBits : headingAccDegBits);
    // magFitError: 1.5f (0x3fc00000) when calibrated (>=1), 25.0f (0x41c80000) when low/uncal
    putLe32(p + 0x48, (magCalAccuracy >= 1) ? 0x3fc00000u : 0x41c80000u);
    for (unsigned i = 0; i < 3; ++i) putLe32(p + 0x4c + 4 * i, 0u);
    putLe64(p + 0x58, nsToFloat64SecBits(timestampNs));
    putLe64(p + 0x60, machTicks);
}

} // namespace OpdSensorFusion

// Outer Application (0xFF00, 0x03) -> PrimaryUsagePage=0xFF00, PrimaryUsage=3 before registerService()!
// Inner Physical (0x20, 0x73) -> matches IOHIDEventDriver "HID Sensor" & parseAccelElement().
static const unsigned char accelDescriptor[]={
    0x06,0x00,0xff, 0x09,0x03, 0xa1,0x01,
    0x05,0x20, 0x09,0x73, 0xa1,0x00, 0x85,0x04,
    0x0a,0x53,0x04, 0x0a,0x54,0x04, 0x0a,0x55,0x04,
    0x16,0x00,0x80, 0x26,0xff,0x7f, 0x36,0x00,0x80, 0x46,0xff,0x7f, 0x55,0x0d,
    0x75,0x10, 0x95,0x03, 0x81,0x02,
    0xc0, 0xc0
};
// Device orientation (report 5): the seven Apple motion orientation flags (page 0xff0c, usages 0x64 ambiguous, 0x65 portrait, 0x66
// portrait upside down, 0x67 landscape left, 0x68 landscape right, 0x69 face up, 0x6a face down; the range parseDeviceOrientationElement
// of the donor IOHIDEventDriver checks) as one bit each. handleDeviceOrientationReport sends an orientation event (CM usage type) for
// a flag that went from 0 to 1.
// After the flags, an AppleVendor Message physical collection (0xff00/0x23) with one 64-bit element on page 0xff15, usage 2: the
// sample's timestamp. IOHIDEventDriver turns an element of such a collection into a vendor-defined child event of the next event it
// dispatches (handleVendorMessageReport, kIOHandleChildVendorMessageReport), and locationd reads its orientation sample time from
// exactly that child (0x1014899d4 in the 21H461 locationd: first child, page 0xff15, usage 2, 8 bytes). Without it every orientation
// arrived with time 0 and CLOrientationNotifier::notifyAOO dropped it: "Skipping stale orientation (N @ 0)" (main4). The value only has
// to grow; the device puts mach_absolute_time() in it. Report 5 is 10 bytes: id, flags, 8 bytes of time.
static const unsigned char orientDescriptor[]={
    0x05,0x20,0x09,0x8a,0xa1,0x01,0x85,0x05,
    0x06,0x0c,0xff,0x19,0x64,0x29,0x6a,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x07,0x81,0x02,
    0x75,0x01,0x95,0x01,0x81,0x03,
    0x06,0x00,0xff,0x09,0x23,0xa1,0x00,
    0x06,0x15,0xff,0x09,0x02,0x15,0x00,0x26,0xff,0x00,0x75,0x40,0x95,0x01,0x81,0x02,
    0xc0,0xc0
};
// Gyro (report 6): 3 signed axes, +/-4096 deg/s at 0.001 deg/s.
static const unsigned char gyroDescriptor[]={
    0x06,0x00,0xff, 0x09,0x09, 0xa1,0x01,
    0x05,0x20, 0x09,0x7a, 0xa1,0x00, 0x85,0x06,
    0x0a,0x57,0x04, 0x0a,0x58,0x04, 0x0a,0x59,0x04,
    0x17,0x00,0x80,0xc1,0xff, 0x27,0x00,0x80,0x3e,0x00,
    0x37,0x00,0x80,0xc1,0xff, 0x47,0x00,0x80,0x3e,0x00, 0x55,0x0d,
    0x75,0x20, 0x95,0x03, 0x81,0x02,
    0xc0, 0xc0
};

// Compass / Magnetometer (report 7): Data Field Magnetic Flux X/Y/Z (0x485-0x487) in Compass 3D
// (0x20/0x8b), int32 in m-uT with unit exponent -3 -> uT (avoids int16 32.7 uT saturation).
// Outer Application (0xFF00, 0x0A = 10, kHIDUsage_AppleVendor_Compass) -> fixes RC-1 & RC-2!
static const unsigned char magDescriptor[]={
    0x06,0x00,0xff, 0x09,0x0a, 0xa1,0x01,
    0x05,0x20, 0x09,0x8b, 0xa1,0x00, 0x85,0x07,
    0x0a,0x85,0x04, 0x0a,0x86,0x04, 0x0a,0x87,0x04,
    0x17,0x00,0x00,0x00,0x80, 0x27,0xff,0xff,0xff,0x7f,
    0x37,0x00,0x00,0x00,0x80, 0x47,0xff,0xff,0xff,0x7f, 0x55,0x0d,
    0x75,0x20, 0x95,0x03, 0x81,0x02,
    0xc0, 0xc0
};
// SPU Sensor Fusion & AOP Compass descriptors (motion = 5..8):
// - Outer Application (0xFF0C, usage) -> DeviceUsagePairs[0] -> PrimaryUsagePage=0xFF0C, PrimaryUsage=4/5/7/8
// - Middle Physical (0xFF0C, 0x03)    -> DeviceUsagePairs[1] -> matches IOHIDEventDriver "HID Sensor" Info.plist!
// - Inner Physical (0xFF00, 0x23)     -> parent collection for parseVendorMessageElement()!
#define OPD_SPU_VENDOR_DESC(reportId, usageLo, byteLen) \
    0x06,0x0c,0xff, 0x09,(usageLo), 0xa1,0x01, \
    0x06,0x0c,0xff, 0x09,0x03, 0xa1,0x00, \
    0x06,0x00,0xff, 0x09,0x23, 0xa1,0x00, \
    0x85,(reportId), \
    0x06,0x0c,0xff, 0x09,(usageLo), \
    0x15,0x00, 0x26,0xff,0x00, 0x75,0x08, 0x95,(byteLen), 0x81,0x02, \
    0xc0, 0xc0, 0xc0
static const unsigned char spuDm6Descriptor[]    = { OPD_SPU_VENDOR_DESC(0x08, 0x05, 60)  }; // motion=5: {0xFF0C, 5} 6-axis DM
static const unsigned char spuDm9Descriptor[]    = { OPD_SPU_VENDOR_DESC(0x09, 0x04, 108) }; // motion=6: {0xFF0C, 4} 9-axis DM
static const unsigned char aopCompassDescriptor[]= { OPD_SPU_VENDOR_DESC(0x0a, 0x08, 108) }; // motion=7: {0xFF0C, 8} AOP Compass
static const unsigned char spuGyroDmDescriptor[] = { OPD_SPU_VENDOR_DESC(0x0b, 0x07, 60)  }; // motion=8: {0xFF0C, 7} 3-axis Gyro DM
#undef OPD_SPU_VENDOR_DESC
class NativeHidInput;
struct CaiMotionFrame {
    uint64_t version, packed, sampled;
    uint32_t epoch;
    int32_t xyz[3];
};
struct CaiFusionState {
    uint64_t gyroTicks=0, gyroVersion=0;
    // Arrival times in the same mach_absolute_time domain, never wall time.
    uint32_t epoch=0;
    uint64_t accelTick=0, magTick=0, gameTick=0, rotvTick=0;
    static bool recent(uint64_t tick,uint64_t now) {
        if(!tick || tick>now)return false;
        uint64_t ns=0;
        absolutetime_to_nanoseconds(now-tick,&ns);
        return ns<=250000000ull;
    }
    bool ready(unsigned motion,uint32_t current,uint64_t now) const {
        if(epoch!=current || !recent(gyroTicks,now) || !recent(accelTick,now))return false;
        if(motion==6 || motion==7)
            return recent(magTick,now) && (!hasSeeRotv || recent(rotvTick,now));
        return !hasSeeGameRv || recent(gameTick,now);
    }
    void begin(uint32_t current) {
        if(epoch==current)return;
        // A previous subscription must not supply vectors or calibration.
        // Preserve monotonic versions across both display and ADSP epochs.
        const uint64_t prev=version, gyroPrev=gyroVersion;
        const bool logged=fallbackLogged;
        *this=CaiFusionState{};
        epoch=current;
        version=prev;
        gyroVersion=gyroPrev;
        fallbackLogged=logged;
    }
    uint64_t version = 0;
    uint64_t sampledTicks = 0;
    int32_t accelMilli[3]{}, magMilli[3]{};
    uint32_t accelGBits[3]{}, gyroRadBits[3]{}, magUtBits[3]{};
    uint32_t magBiasBits[3] = {0, 0, 0};
    uint32_t gameQuatBits[4] = {0, 0, 0, 0x3f800000u};
    uint32_t rotvQuatBits[4] = {0, 0, 0, 0x3f800000u};
    uint32_t headingAccDegBits = 0xbf800000u; // unavailable
    int8_t magCalAcc = -1; // Unknown until reported by SEE
    bool hasSeeGameRv = false;
    bool hasSeeRotv = false;
    bool hasAccel = false;
    bool hasMag = false;
    bool fallbackLogged = false;
};
static CaiFusionState caiFusion;
static CaiMotionFrame caiFrames[3];
static NativeHidInput *caiTargets[8];
static IOLock *caiMotionLock;
// SEE can start before the HID services. Keep the latest sample across attach.
static IOLock *motionLock(){
    auto *lock=__atomic_load_n(&caiMotionLock,__ATOMIC_ACQUIRE);
    if(!lock){
        IOLock *fresh=IOLockAlloc();
        if(!fresh)return nullptr;
        if(__atomic_compare_exchange_n(&caiMotionLock,&lock,fresh,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            return fresh;
        IOLockFree(fresh);
    }
    return lock;
}
static CaiMotionFrame readMotion(unsigned sensor){
    IOLock *lock=motionLock();
    if(!lock)return {};
    IOLockLock(lock);
    const auto frame=caiFrames[sensor];
    IOLockUnlock(lock);
    return frame;
}
static volatile uint32_t caiHid[8][4];
extern "C" void cai_motion_log(){
    const uint64_t a=readMotion(0).packed;
    IOLog("cai-motion: accel=%u/%u/%u orientation=%u/%u/%u gyro=%u/%u/%u mag=%u/%u/%u code=%u xyz=%d/%d/%d\n",
        caiHid[0][0],caiHid[0][1],caiHid[0][2],caiHid[1][0],caiHid[1][1],caiHid[1][2],
        caiHid[2][0],caiHid[2][1],caiHid[2][2],caiHid[3][0],caiHid[3][1],caiHid[3][2],caiHid[1][3],
        int(int16_t(a)),int(int16_t(a>>16)),int(int16_t(a>>32)));
}
class PadVolumeKeys : public IOHIDDevice {
    OSDeclareDefaultStructors(PadVolumeKeys)
    IOWorkLoop *loop = nullptr;
    uint8_t activeMask = 0;
public:
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("SPMI"); }
    OSString *newProductString() const override { return OSString::withCString("OPD2404 hardware buttons"); }

    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) return kIOReturnBadArgument;
        static const uint8_t bytes[] = {
            0x05,0x0c, 0x09,0x01, 0xa1,0x01, 0x85,0x01, // Consumer Control, report 1
            0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x02,
            0x09,0xe9,                                  // Volume Increment (bit 0)
            0x09,0xea,                                  // Volume Decrement (bit 1)
            0x81,0x02,
            0x75,0x06, 0x95,0x01, 0x81,0x03, 0xc0       // padding
        };
        *out = IOBufferMemoryDescriptor::withBytes(bytes, sizeof(bytes), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        return loop && setProperty("Built-In", true) && setProperty("HIDDefaultBehavior", true)
            && IOHIDDevice::start(provider);
    }
    void free() override {
        OSSafeReleaseNULL(loop);
        IOHIDDevice::free();
    }
    IOReturn send(const uint8_t *data, size_t length) {
        auto *report = IOBufferMemoryDescriptor::withBytes(data, length, kIODirectionNone);
        if (!report) return kIOReturnNoMemory;
        const IOReturn result = handleReport(report, kIOHIDReportTypeInput, 0);
        report->release();
        return result;
    }
    IOReturn setButtons(uint8_t mask) {
        return loop->runAction([](OSObject *owner, void *bits, void *, void *, void *) -> IOReturn {
            auto *device = static_cast<PadVolumeKeys *>(owner);
            const uint8_t next = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(bits) & 3u);
            if (next == device->activeMask) return kIOReturnSuccess;
            const uint8_t report[] = {1, next};
            const IOReturn status = device->send(report, sizeof(report));
        {
            static unsigned reports[2];
            const unsigned deliveredCount=__atomic_add_fetch(&reports[status!=0],1u,__ATOMIC_RELAXED);
            if (deliveredCount==1u || !(status ? deliveredCount & (deliveredCount-1u) : deliveredCount & 65535u))
                UNIXNU_FIX_LOG("Stage-1-REG","Input","volume asleep=%u hid_rc=%x ok=%u failed=%u",
                    unsigned(opd2404_gop_asleep()), unsigned(status),
                    __atomic_load_n(&reports[0],__ATOMIC_RELAXED), __atomic_load_n(&reports[1],__ATOMIC_RELAXED));
        }
            if (status == kIOReturnSuccess) device->activeMask = next;
            return status;
        }, this, reinterpret_cast<void *>(static_cast<uintptr_t>(mask)), nullptr);
    }
};
OSDefineMetaClassAndStructors(PadVolumeKeys, IOHIDDevice)


static PadVolumeKeys *volumeKeys;
extern "C" bool cai_volume_ready(){return __atomic_load_n(&volumeKeys,__ATOMIC_ACQUIRE)!=nullptr;}
static void caiVolumeStart(IOService *provider){
    if(cai_volume_ready())return;
    auto *vol = new PadVolumeKeys;
    if (vol) {
        bool volAttached = vol->init() && vol->attach(provider);
        if (volAttached && vol->start(provider)) {
            __atomic_store_n(&volumeKeys, vol, __ATOMIC_RELEASE);
        } else {
            if (volAttached) vol->detach(provider);
            vol->release();
        }
    }
}
extern "C" IOReturn opd2404_volume_keys_send(bool volUp, bool volDown)
{
    auto *device = __atomic_load_n(&volumeKeys, __ATOMIC_ACQUIRE);
    const uint8_t mask = (volUp ? 1u : 0u) | (volDown ? 2u : 0u);
    return device ? device->setButtons(mask) : kIOReturnNotReady;
}
// The consumer report is the existing one-byte button mask, without a
// typeable keyboard application or a dummy boot keyboard report.
static const unsigned char caiButtonsDescriptor[]={
    0x05,0x0c,0x09,0x01,0xa1,0x01,0x85,0x02,
    0x09,0x40,0x09,0x30,0x09,0xe9,0x09,0xea,
    0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x04,0x81,0x02,
    0x75,0x04,0x95,0x01,0x81,0x03,0xc0
};
// Only actual sources may advertise their reports. Keep the digitizer as
// the first application so clients see the correct usage on first match.
static size_t caiHidProfile(unsigned motion, bool touchOnly, bool touchEnabled,
                            unsigned char *dst,size_t capacity) {
    const unsigned char *first=nullptr;
    size_t bytes=0;
    if(motion>8 || !dst || (motion && (touchEnabled || touchOnly))) return 0;
    if(motion==1) {first=accelDescriptor;bytes=sizeof(accelDescriptor);}
    else if(motion==2) {first=orientDescriptor;bytes=sizeof(orientDescriptor);}
    else if(motion==3) {first=gyroDescriptor;bytes=sizeof(gyroDescriptor);}
    else if(motion==4) {first=magDescriptor;bytes=sizeof(magDescriptor);}
    else if(motion==5) {first=spuDm6Descriptor;bytes=sizeof(spuDm6Descriptor);}
    else if(motion==6) {first=spuDm9Descriptor;bytes=sizeof(spuDm9Descriptor);}
    else if(motion==7) {first=aopCompassDescriptor;bytes=sizeof(aopCompassDescriptor);}
    else if(motion==8) {first=spuGyroDmDescriptor;bytes=sizeof(spuGyroDmDescriptor);}
    else if(touchOnly || touchEnabled) {first=touchDescriptor;bytes=sizeof(touchDescriptor);}
    const size_t buttons=(!motion && !touchOnly)?sizeof(caiButtonsDescriptor):0;
    if(bytes>capacity || buttons>capacity-bytes) return 0;
    if(bytes) memcpy(dst,first,bytes);
    if(buttons) memcpy(dst+bytes,caiButtonsDescriptor,buttons);
    return bytes+buttons;
}
class NativeHidInput : public IOHIDDevice {
    OSDeclareDefaultStructors(NativeHidInput)
    IOWorkLoop *inputLoop=nullptr;
    IOTimerEventSource *timer=nullptr;
    bool down=false;
    uint8_t buttons=0;   // report 2 bits held by the hardware buttons
    bool touchEnabled=false;
    // The digitizer is a separate service from the keyboard: backboardd matches digitizers by primary usage page/usage
    // (Digitizer/Touch Screen) and the Built-In flag, which a combined keyboard-first descriptor would not provide.
    bool touchOnly=false;
    bool caiLegacyHid=false;
    unsigned motion=0,previousOrientation=0;
    uint64_t previousSample=0;
    uint64_t nextMotionDeadline=0;
    uint64_t fusionSeq=0;
    uint32_t motionIntervalUs=16000u;
    bool firstReportLogged=false;
    unsigned matchRetries=0;
    bool motionArmed=false, motionStopping=false;
    OpdOrientation stable;
    ColdPose bootPose;
    static void stampBuiltIn(IORegistryEntry *driver,volatile uint32_t *stats,bool primary) {
        IORegistryEntry *targets[2]={driver,driver->getParentEntry(gIOServicePlane)};
        for(IORegistryEntry *t:targets) {
            if(!t)continue;
            t->setProperty("Built-In",kOSBooleanTrue);
            if(primary){t->setProperty("PrimaryUsagePage",(unsigned long long)0x20,32);t->setProperty("PrimaryUsage",(unsigned long long)0x8a,32);}
        }
        stats[0]=(stats[0]&~0xffu)|2;   // 2: event driver found and stamped
    }
    static void stampMotion(IORegistryEntry *driver,unsigned appleUsage,unsigned sensorUsage,volatile uint32_t *stats) {
        OSArray *pairs=OSArray::withCapacity(2);
        const unsigned values[2][2]={{0xff00,appleUsage},{0x20,sensorUsage}};
        for(unsigned i=0;pairs && i<2;++i) {
            OSDictionary *pair=OSDictionary::withCapacity(2);
            OSNumber *page=OSNumber::withNumber(values[i][0],32),*usage=OSNumber::withNumber(values[i][1],32);
            if(pair && page && usage){pair->setObject("DeviceUsagePage",page);pair->setObject("DeviceUsage",usage);pairs->setObject(pair);}
            OSSafeReleaseNULL(page);OSSafeReleaseNULL(usage);OSSafeReleaseNULL(pair);
        }
        const bool neededBuiltIn = (driver->getProperty("Built-In") != kOSBooleanTrue);
        IORegistryEntry *targets[2]={driver,driver->getParentEntry(gIOServicePlane)};
        for(IORegistryEntry *t:targets) {
            if(!t)continue;
            t->setProperty("Built-In",kOSBooleanTrue);
            t->setProperty("PrimaryUsagePage",(unsigned long long)0xff00,32);
            t->setProperty("PrimaryUsage",(unsigned long long)appleUsage,32);
            if(pairs)t->setProperty("DeviceUsagePairs",pairs);
        }
        OSSafeReleaseNULL(pairs);
        if (neededBuiltIn) {
            if (IOService *svc = OSDynamicCast(IOService, driver)) svc->registerService();
        }
        stats[0]=(stats[0]&~0xffu)|2;   // 2: event driver found and stamped
    }
    static void stampVendorFusion(IORegistryEntry *driver, unsigned vendorUsage, volatile uint32_t *stats) {
        const bool neededBuiltIn = (driver->getProperty("Built-In") != kOSBooleanTrue);
        IORegistryEntry *targets[2]={driver,driver->getParentEntry(gIOServicePlane)};
        for(IORegistryEntry *t:targets) {
            if(!t)continue;
            t->setProperty("Built-In",kOSBooleanTrue);
            t->setProperty("PrimaryUsagePage",(unsigned long long)0xff0c,32);
            t->setProperty("PrimaryUsage",(unsigned long long)vendorUsage,32);
        }
        if (neededBuiltIn) {
            if (IOService *svc = OSDynamicCast(IOService, driver)) svc->registerService();
        }
        stats[0]=(stats[0]&~0xffu)|2;
    }

    unsigned motionSensor() const {return motion<=2?0:(motion<=4?motion-2:0);}
    uint64_t currentSourceVersion() const {
        if (motion >= 5) {
            IOLock *lock = motionLock();
            if (!lock) return 0;
            IOLockLock(lock);
            const uint64_t v = motion==8 ? caiFusion.gyroVersion : caiFusion.version;
            IOLockUnlock(lock);
            return v;
        }
        return readMotion(motionSensor()).version;
    }
    // Serialized by inputLoop with tick(). Honour client ReportInterval,
    // without moving a pending deadline when a burst of samples arrives.
    static IOReturn armMotion(OSObject *owner,void *,void *,void *,void *) {
        auto *self=static_cast<NativeHidInput *>(owner);
        if(self->motionStopping || self->motionArmed || opd2404_gop_asleep() ||
           self->currentSourceVersion()==self->previousSample)return kIOReturnSuccess;
        const uint64_t now=mach_absolute_time();
        const auto due=self->nextMotionDeadline>now?self->nextMotionDeadline:now;
        auto rc=self->timer->wakeAtTime(due);
        self->motionArmed=rc==kIOReturnSuccess;
        return rc;
    }
    static IOReturn stopMotion(OSObject *owner,void *,void *,void *,void *) {
        auto *self=static_cast<NativeHidInput *>(owner);
        self->motionStopping=true;
        self->motionArmed=false;
        self->timer->cancelTimeout();
        return kIOReturnSuccess;
    }
    uint64_t lastFusionTick=0;
    uint32_t lastFusionEpoch=0;
    void motionTick(){
        motionArmed=false;
        if(motionStopping)return;
        if(!hasEventDriverCached()){
            // Bound initial probing. Late matches retry on incoming data only.
            clock_interval_to_deadline(250,kMillisecondScale,&nextMotionDeadline);
            if(matchRetries<8){
                ++matchRetries;
                motionArmed=timer->wakeAtTime(nextMotionDeadline)==kIOReturnSuccess;
            }
            return;
        }
        if (opd2404_gop_asleep()) {
            if (motion == 2) bootPose.end();
            return;
        }
        if (motion >= 5) {
            IOLock *lock = motionLock();
            if (!lock) return;
            IOLockLock(lock);
            const CaiFusionState snap = caiFusion;
            IOLockUnlock(lock);
            const bool gyroOnly=motion==8;
            const uint64_t version=gyroOnly?snap.gyroVersion:snap.version;
            if(version==previousSample || (!gyroOnly && !snap.hasAccel && !snap.hasSeeGameRv && !snap.hasSeeRotv))return;
            const uint64_t ticks=gyroOnly?snap.gyroTicks:snap.sampledTicks;
            const auto epoch=cai_pose_epoch();
            if(!snap.ready(motion,epoch,mach_absolute_time()))return;
            previousSample=version;
            const uint32_t ivUs = __atomic_load_n(&motionIntervalUs, __ATOMIC_RELAXED);
            clock_interval_to_deadline(ivUs >= 4000u ? ivUs : 16000u, kMicrosecondScale, &nextMotionDeadline);
            uint64_t sampleNs=0;
            absolutetime_to_nanoseconds(ticks,&sampleNs);
            // Only AOP carries dt. The other v2 report uses heading accuracy.
            uint32_t dtSecBits=0;
            if (motion == 7) {
                uint64_t dtNs=20000000ull;
                if(lastFusionEpoch==epoch && lastFusionTick && ticks>lastFusionTick){
                    absolutetime_to_nanoseconds(ticks-lastFusionTick,&dtNs);
                    if(dtNs<2000000ull || dtNs>250000000ull)dtNs=20000000ull;
                }
                dtSecBits=OpdSensorFusion::ratioToFloat32Bits(static_cast<int64_t>(dtNs), 1000000000ull);
            }
            lastFusionTick=ticks;
            lastFusionEpoch=epoch;
            unsigned char vrep[109]{};
            size_t vlen = 0;
            ++fusionSeq;
            if (motion == 5 || motion == 8) {
                const uint8_t rid = (motion == 5) ? 8u : 11u;
                OpdSensorFusion::buildSpuV4Report60(
                    rid, fusionSeq, snap.gameQuatBits, snap.accelGBits, snap.gyroRadBits, sampleNs, vrep);
                vlen = 61;
            } else {
                const uint8_t rid = (motion == 6) ? 9u : 10u;
                const bool isAop = (motion == 7);
                OpdSensorFusion::buildSpuV2Report108(
                    rid, isAop, snap.magCalAcc, fusionSeq,
                    snap.magUtBits, snap.magBiasBits, snap.rotvQuatBits,
                    snap.accelGBits, snap.gyroRadBits,
                    snap.headingAccDegBits, dtSecBits, sampleNs, snap.sampledTicks, vrep);
                vlen = 109;
            }
            if(epoch!=cai_pose_epoch() || opd2404_gop_asleep())return;
            auto *vb = IOBufferMemoryDescriptor::withBytes(vrep, vlen, kIODirectionNone);
            const auto vrc = vb ? submitReport(vb) : kIOReturnNoMemory;
            OSSafeReleaseNULL(vb);
            auto *vc = caiHid[motion - 1];
            if (vrc == kIOReturnSuccess) {
                vc[1] = vc[1] + 1;
                if (!firstReportLogged) {
                    firstReportLogged = true;
                    UNIXNU_FIX_LOG("Stage-1", "Sensors",
                        "SPU/AOP first report dispatched motion=%u reportID=%u len=%u seeRotv=%u seeGameRv=%u calAcc=%d",
                        motion, unsigned(vrep[0]), unsigned(vlen),
                        unsigned(snap.hasSeeRotv), unsigned(snap.hasSeeGameRv), int(snap.magCalAcc));
                }
            } else {
                vc[2] = vc[2] + 1;
            }
            return;
        }
        const auto frame=readMotion(motionSensor());
        if(frame.version==previousSample || frame.epoch!=cai_pose_epoch() ||
           !CaiFusionState::recent(frame.sampled,mach_absolute_time()))return;
        previousSample=frame.version;
        const uint32_t ivUs = __atomic_load_n(&motionIntervalUs, __ATOMIC_RELAXED);
        clock_interval_to_deadline(ivUs >= 4000u ? ivUs : 16000u, kMicrosecondScale, &nextMotionDeadline);
        unsigned char report[13]={static_cast<unsigned char>(motion+3)};
        unsigned reportedOrientation=0;
        size_t len=7;
        if(motion==3){
            r3GyroPayload(frame.xyz,report+1);
            len=13;
        }else if(motion==4){
            for(unsigned i=0;i<3;++i){
                const uint32_t u=static_cast<uint32_t>(frame.xyz[i]);
                for(unsigned j=0;j<4;++j)report[1+i*4+j]=static_cast<unsigned char>(u>>(8*j));
            }
            len=13;
        }else{
            const uint64_t value=frame.packed;
            if(motion==2){
                const uint32_t epoch=cai_pose_epoch();
                const uint64_t stamp=frame.sampled;
                if(opd2404_gop_asleep()){bootPose.end();return;}
                if(!stamp || frame.epoch!=epoch)return;
                const uint64_t current=mach_absolute_time();
                uint64_t ns=0,age=0;
                if(stamp>current)return;
                absolutetime_to_nanoseconds(current-stamp,&age);
                if(!ColdPose::fresh(stamp,current,age))return;
                absolutetime_to_nanoseconds(stamp,&ns);
                const unsigned real=stable.next(value,ns,1000000000ull,false,epoch,false);
                if(stable.candidate && stable.candidate!=5)bootPose.end();
                const unsigned code=bootPose.select(real,ns,epoch,
                    __atomic_load_n(&opd2404_direct_latches,__ATOMIC_RELAXED),
                    stable.seenUpright,stable.resumePending);
                if(!code)return;
                // Never synthesize periodic replays of an unchanged pose.
                // A new epoch follows display wake or an ADSP reconnection.
                if(code==previousOrientation && !stable.resumeEdge())return;
                for(unsigned i=0;i<8;++i)report[2+i]=static_cast<unsigned char>(stamp>>(8*i));
                if(code==previousOrientation){
                    // A held HID bit does not create a rising edge.
                    auto *clear=IOBufferMemoryDescriptor::withBytes(report,10,kIODirectionNone);
                    const auto status=clear?submitReport(clear):kIOReturnNoMemory;
                    OSSafeReleaseNULL(clear);
                    if(status!=kIOReturnSuccess){caiHid[1][2]=caiHid[1][2]+1;return;}
                    previousOrientation=0;
                }
                reportedOrientation=code;
                report[1]=static_cast<unsigned char>(1u<<code);
                len=10;
            }else for(unsigned i=0;i<6;++i)report[1+i]=static_cast<unsigned char>(value>>(8*i));
        }
        auto *b=IOBufferMemoryDescriptor::withBytes(report,len,kIODirectionNone);
        auto rc=b?submitReport(b):kIOReturnNoMemory;
        OSSafeReleaseNULL(b);
        auto *c=caiHid[motion-1];
        if(rc==kIOReturnSuccess){
            c[1]=c[1]+1;
            if(!firstReportLogged){
                firstReportLogged=true;
                UNIXNU_FIX_LOG("Stage-1", "Sensors", "Raw HID first report dispatched motion=%u reportID=%u len=%u",
                    motion, unsigned(report[0]), unsigned(len));
            }
            if(motion==2){stable.sent();previousOrientation=reportedOrientation;c[3]=previousOrientation;}
        }else c[2]=c[2]+1;
    }
    bool eventDriverFound=false;
    IOReturn submitReport(IOMemoryDescriptor *report) {
#if defined(NATIVE_HID_SOURCE_API) && NATIVE_HID_SOURCE_API
        return handleReport(report,kIOHIDReportTypeInput,0);
#else
        return handleReport(report,0,0);
#endif
    }
    uint32_t lastSeq=0;
    R5TouchFlow touchFlow{};
    uint64_t lastTouchTime=0;
    unsigned mergedMoves=0, multiSessions=0, touchFailures=0, recoveredLifts=0;
    unsigned touchDowns=0, touchUps=0;
    bool multiSession=false;

    static uint64_t r5ReportCounts() {
        return (uint64_t(__atomic_load_n(&cai_touch_metrics[10],__ATOMIC_RELAXED))<<32) |
               __atomic_load_n(&cai_touch_metrics[9],__ATOMIC_RELAXED);
    }
    static void r5Notify(void *context) {
        const uint64_t begin = r5TouchBegin();
        if (!begin) return touchNotify(context);
        const unsigned seq = native_touch_seq;
        const uint64_t before = r5ReportCounts();
        touchNotify(context);
        const uint64_t end = mach_absolute_time();
        r5TouchEnd(begin,end,seq,native_touch_seq,before,r5ReportCounts());
    }
    static unsigned transformCoordinate(int value,int maximum) {
        if(value<0)value=0;if(value>=maximum)value=maximum-1;
        return (unsigned)((long long)value*32767/(maximum-1));
    }
    // One finger set to the event driver. The touch thread (kits/sheng/TouchProbe.cpp) calls touchNotify after it publishes a frame; there is no timer
    // watching the seqlock any more (it woke the work loop every 8 ms for nothing).
    static void touchNotify(void *context) {
        NativeHidInput *self=static_cast<NativeHidInput *>(context);
        if(self && self->inputLoop)self->inputLoop->runAction(&NativeHidInput::touchAction,self);
    }
    static IOReturn touchAction(OSObject *owner,void *,void *,void *,void *) {
        NativeHidInput *self=OSDynamicCast(NativeHidInput,owner);if(!self)return kIOReturnSuccess;
        self->touchSend();
        return kIOReturnSuccess;
    }
    void touchSend() {
        NativeHidInput *self=this;
        if(!self->hasEventDriverCached())return;
        uint32_t before=native_touch_seq;
        if((before&1) || before==self->lastSeq)return;
        __asm__ volatile("dmb ish":::"memory");
        unsigned count=native_touch_count;if(count>TOUCH_FINGERS)count=TOUCH_FINGERS;
        int ids[TOUCH_FINGERS],xs[TOUCH_FINGERS],ys[TOUCH_FINGERS];
        for(unsigned i=0;i<count;++i){ids[i]=native_touch_ids[i];xs[i]=native_touch_xs[i];ys[i]=native_touch_ys[i];}
        __asm__ volatile("dmb ish":::"memory");
        if(native_touch_seq!=before)return;      // torn read: retry on the next tick
        self->lastSeq=before;
        // Sizes follow the axis maxima of the touch core: 30480 long, 20320 short, mapped to the same 0..32767 range.
        R5TouchFrame next{};
        // v519: DPU caiFacing() is unconditionally logical (0 flip) across Portrait & Landscape,
        // so finger touch unconditionally matches physical (sy, 2119-sx) alongside Apple Pencil.
        (void)__atomic_load_n(&cai_panel_turn,__ATOMIC_ACQUIRE);
        for(unsigned i=0;i<count;++i) {
            unsigned x=32767u-transformCoordinate(ys[i],20320);
            unsigned y=transformCoordinate(xs[i],30480);
            next.add(unsigned(ids[i]),x,y);
        }
        // At most one required release barrier plus one current report. The
        // point worker republishes every active poll (also in IRQ timeout mode).
        for (unsigned pass=0; pass<2; ++pass) {
            R5TouchFrame wire{};
            unsigned downCount=0;
            const uint64_t now=mach_absolute_time();
            uint64_t age=UINT64_MAX;
            if (lastTouchTime && now>=lastTouchTime)
                absolutetime_to_nanoseconds(now-lastTouchTime,&age);
            const bool retrying=touchFlow.pending!=0;
            const auto action=touchFlow.prepare(next,age,wire,downCount);
            if (action==R5TouchFlow::Idle) return;
            if (action==R5TouchFlow::Merge) { ++mergedMoves; return; }
            if (!deliverTouch(wire,downCount,retrying)) return;
            lastTouchTime=now;
            if (action!=R5TouchFlow::LiftFirst) return;
        }
    }
    bool deliverTouch(const R5TouchFrame &wire,unsigned downCount,bool retrying) {
        if(downCount>=2)edge::native_touch_hid_multi[0]=edge::native_touch_hid_multi[0]+1;
        if(downCount>edge::native_touch_hid_multi[1])edge::native_touch_hid_multi[1]=downCount;
        edge::native_touch_hid_multi[2]=edge::native_touch_hid_multi[2]+wire.count-downCount;
        auto *buffer=IOBufferMemoryDescriptor::withBytes(&wire,sizeof(wire),kIODirectionNone);
        IOReturn result=buffer?submitReport(buffer):kIOReturnNoMemory;
        OSSafeReleaseNULL(buffer);
        native_hid_input_observed(6,result);
        __atomic_fetch_add(&cai_touch_metrics[result?10:9],1u,__ATOMIC_RELAXED);
        {
            static unsigned reports[2];
            const unsigned deliveredCount=__atomic_add_fetch(&reports[result!=0],1u,__ATOMIC_RELAXED);
            if (deliveredCount==1u || !(result ? deliveredCount & (deliveredCount-1u) : deliveredCount & 65535u))
                UNIXNU_FIX_LOG("Stage-1-REG","Input","touch asleep=%u hid_rc=%x ok=%u failed=%u",
                    unsigned(opd2404_gop_asleep()), unsigned(result),
                    __atomic_load_n(&reports[0],__ATOMIC_RELAXED), __atomic_load_n(&reports[1],__ATOMIC_RELAXED));
        }
        __atomic_store_n(&cai_touch_metrics[11],uint32_t(result),__ATOMIC_RELAXED);
        const unsigned retry=__atomic_load_n(&cai_touch_metrics[12],__ATOMIC_RELAXED);
        if (result && !downCount && retry<3) {
            __atomic_store_n(&cai_touch_metrics[12],retry+1,__ATOMIC_RELEASE);
            __atomic_fetch_add(&cai_touch_metrics[13],1u,__ATOMIC_RELAXED);
        } else {
            __atomic_store_n(&cai_touch_metrics[12],0u,__ATOMIC_RELEASE);
        }
        if (!result) {
            const bool pressed=downCount!=0;
            if (pressed!=(touchFlow.active.count!=0)) {
                cai_cpu_input_edge(pressed);
                cai_gpu_input_edge(pressed);
            }
            if (retrying) ++recoveredLifts;
            touchDowns+=wire.count-touchFlow.active.count;
            touchUps+=wire.count-downCount;
            touchFlow.commit(wire,downCount);
            if (downCount>=2) multiSession=true;
            if (!pressed && multiSession) {
                multiSession=false;
                ++multiSessions;
                if (!(multiSessions & (multiSessions-1u)) || !(multiSessions & 31u))
                    UNIXNU_FIX_LOG("MultiTouch","HID","sessions=%u merged=%u recovered=%u failed=%u peak=%u down=%u up=%u dispatched=%u",
                        multiSessions,mergedMoves,recoveredLifts,touchFailures,edge::native_touch_hid_multi[1],
                        touchDowns,touchUps,edge::native_touch_edge_stats[1]);
            }
        } else {
            lastTouchTime=0;
            ++touchFailures;
            if (!(touchFailures & (touchFailures-1u)))
                UNIXNU_FIX_LOG("MultiTouch","HID","FALLBACK rc=%x failures=%u lift=%u",
                    unsigned(result),touchFailures,unsigned(touchFlow.pending!=0));
        }
        native_touch_hid_reports=native_touch_hid_reports+1;
        return !result;
    }
    // The button driver's thread calls buttonsNotify on every change of the pressed set.
    static void buttonsNotify(void *context,uint32_t mask) {
        NativeHidInput *self=static_cast<NativeHidInput *>(context);
        if(self && self->inputLoop)self->inputLoop->runAction(&NativeHidInput::buttonsAction,self,reinterpret_cast<void *>(uintptr_t(mask)));
    }
    static IOReturn buttonsAction(OSObject *owner,void *mask,void *,void *,void *) {
        NativeHidInput *self=OSDynamicCast(NativeHidInput,owner);if(!self)return kIOReturnSuccess;
        self->buttons=static_cast<uint8_t>(uintptr_t(mask)&0xe);
        if(!self->hasEventDriverCached())return kIOReturnSuccess;
        unsigned char report[]={2,static_cast<unsigned char>((self->down?1:0)|self->buttons)};
        IOBufferMemoryDescriptor *buffer=IOBufferMemoryDescriptor::withBytes(report,sizeof(report),kIODirectionNone);
        IOReturn result=buffer?self->submitReport(buffer):kIOReturnNoMemory;
        OSSafeReleaseNULL(buffer);
        native_hid_input_observed(4,result);
        {
            static unsigned reports[2];
            const unsigned deliveredCount=__atomic_add_fetch(&reports[result!=0],1u,__ATOMIC_RELAXED);
            if (deliveredCount==1u || !(result ? deliveredCount & (deliveredCount-1u) : deliveredCount & 65535u))
                UNIXNU_FIX_LOG("Stage-1-REG","Input","keys asleep=%u hid_rc=%x ok=%u failed=%u",
                    unsigned(opd2404_gop_asleep()), unsigned(result),
                    __atomic_load_n(&reports[0],__ATOMIC_RELAXED), __atomic_load_n(&reports[1],__ATOMIC_RELAXED));
        }
        return kIOReturnSuccess;
    }
    bool hasEventDriverCached() {
        if(!eventDriverFound) {
            IORegistryEntry *driver=eventDriver(this,4);
            if(driver) IOLog("cai-input: profile=%u motion=%u screen=%u buttons=%u matched=1\n",
                unsigned(!caiLegacyHid),motion,unsigned(touchOnly||touchEnabled),unsigned(!motion&&!touchOnly));
            if(driver && motion==1)stampMotion(driver,3,0x73,caiHid[0]);
            if(driver && motion==2)stampBuiltIn(driver,caiHid[1],true);
            if(driver && motion==3)stampMotion(driver,9,0x7a,caiHid[2]);
            if(driver && motion==4)stampMotion(driver,10,0x8b,caiHid[3]);
            if(driver && motion==5)stampVendorFusion(driver,5,caiHid[4]);
            if(driver && motion==6)stampVendorFusion(driver,4,caiHid[5]);
            if(driver && motion==7)stampVendorFusion(driver,8,caiHid[6]);
            if(driver && motion==8)stampVendorFusion(driver,7,caiHid[7]);
            if(driver && (touchEnabled || touchOnly)) {
                edge::install(driver);
                if(edge::native_touch_edge_stats[0])
                    UNIXNU_FIX_LOG("Stage-R2","Navigation","edge=1 screen=%u", unsigned(!opd2404_gop_asleep()));
                else
                    UNIXNU_FIX_FALLBACK("Stage-R2","Navigation","edge=0","ordinary HID only");
            }
            eventDriverFound=driver!=nullptr;
        }
        return eventDriverFound;
    }
    static bool hasEventDriver(IORegistryEntry *parent,unsigned depth) {return eventDriver(parent,depth)!=nullptr;}
    // The IOHIDEventDriver below this device, if one has attached.
    static IORegistryEntry *eventDriver(IORegistryEntry *parent,unsigned depth) {
        if(!depth)return nullptr;
        OSIterator *it=parent->getChildIterator(gIOServicePlane);if(!it)return nullptr;
        IORegistryEntry *found=nullptr;
        while(OSObject *child=it->getNextObject()) {
            IORegistryEntry *entry=OSDynamicCast(IORegistryEntry,child);
            if(!entry)continue;
            found=entry->metaCast("IOHIDEventDriver")?entry:eventDriver(entry,depth-1);
            if(found)break;
        }
        it->release();return found;
    }
    static void tick(OSObject *owner,IOTimerEventSource *source) {
        NativeHidInput *self=OSDynamicCast(NativeHidInput,owner);if(!self)return;
        if(self->motion){self->motionTick();return;}
        if (opd2404_gop_asleep() && !self->down && self->eventDriverFound) {
            source->setTimeoutMS(5000);
            return;
        }
        native_hid_live_checkpoint(self);
        const uint32_t idleTickMs = opd2404_gop_asleep() ? 5000u : 1000u;
        if(self->touchOnly){source->setTimeoutMS(idleTickMs);return;}
        if(!self->down && !self->hasEventDriverCached()) {
            native_hid_input_observed(3,0);
            source->setTimeoutMS(idleTickMs);
            return;
        }
        native_hid_input_observed(3,1);
        if(!self->down && !native_hid_input_requested()) {source->setTimeoutMS(idleTickMs);return;}
        unsigned char report[]={2,static_cast<unsigned char>((self->down?0:1)|self->buttons)};
        IOBufferMemoryDescriptor *buffer=IOBufferMemoryDescriptor::withBytes(report,sizeof(report),kIODirectionNone);
        IOReturn result=buffer?self->submitReport(buffer):kIOReturnNoMemory;
        OSSafeReleaseNULL(buffer);
        native_hid_input_observed(self->down?5:4,result);
        // Always attempt release, even if down returned an error: input must
        // never be left pressed by an ambiguous report completion.
        if(!self->down) {self->down=true;source->setTimeoutMS(100);}
        else {self->down=false;source->setTimeoutMS(1000);}
    }
public:
    void setMotion(unsigned m){motion=m;}
    void motionNotify(){inputLoop->runAction(&NativeHidInput::armMotion,this);}
    void setTouchOnly() {touchOnly=true;}
    IOWorkLoop *getWorkLoop() const override {return inputLoop;}
    OSString *newTransportString() const override {return OSString::withCString(motion?"SPU":(touchOnly || (!caiLegacyHid && touchEnabled))?"SPI":"Virtual");}
    OSString *newProductString() const override {
        return OSString::withCString(
            motion==1?"Accelerometer":motion==2?"Device orientation":motion==3?"Gyro":motion==4?"Compass":
            motion==5?"SPU Inertial 6DoF":motion==6?"SPU Sensor Fusion 9DoF":motion==7?"AOP Compass":
            motion==8?"SPU Gyro 3DoF":touchOnly?"Offline touch digitizer":"Offline HID input probe");
    }
    OSNumber *newVendorIDNumber() const override {
        return motion ? OSNumber::withNumber(0x05acu, 32) : IOHIDDevice::newVendorIDNumber();
    }
    OSNumber *newProductIDNumber() const override {
        return motion ? OSNumber::withNumber(0x8650u + motion, 32) : IOHIDDevice::newProductIDNumber();
    }
    OSNumber *newLocationIDNumber() const override {
        static const uint32_t kLocs[9] = {
            0, 0x02000073u, 0x0200008au, 0x0200007au, 0x0200008bu,
            0x0200ff05u, 0x0200ff04u, 0x0200ff08u, 0x0200ff07u
        };
        return (motion && motion <= 8) ? OSNumber::withNumber(kLocs[motion], 32) : IOHIDDevice::newLocationIDNumber();
    }
    OSNumber *newReportIntervalNumber() const override {
        return motion ? OSNumber::withNumber(__atomic_load_n(&motionIntervalUs, __ATOMIC_RELAXED), 32)
                      : IOHIDDevice::newReportIntervalNumber();
    }
    bool attachToChild(IORegistryEntry *child, const IORegistryPlane *plane) override {
        const bool ok = IOHIDDevice::attachToChild(child, plane);
        if (ok && motion && child && plane == gIOServicePlane) {
            child->setProperty("Built-In", kOSBooleanTrue);
        }
        return ok;
    }
    bool spuIntervalEnabled() const {
        if(motion<5 || motion>8 || caiLegacyHid)return false;
        static int cached=-1;
        int value=__atomic_load_n(&cached,__ATOMIC_RELAXED);
        if(value<0){
            unsigned enabled=1;
            PE_parse_boot_argn("opd-spu-interval",&enabled,sizeof(enabled));
            value=enabled==1;
            __atomic_store_n(&cached,value,__ATOMIC_RELAXED);
        }
        return value;
    }
    size_t withSpuInterval(unsigned char *profile,size_t n,size_t capacity) const {
        // Append one separate Feature ID just before the final two collection
        // ends. Leave the vendor input, report ID and payload unchanged.
        static constexpr uint8_t feature[]={
            0x05,0x20,0x0a,0x0e,0x03,0x85,0x0c,0x15,0x00,0x27,0x90,0xd0,0x03,0x00,
            0x75,0x20,0x95,0x01,0xb1,0x02
        };
        if(!spuIntervalEnabled() || n<3 || n>capacity || sizeof(feature)>capacity-n ||
           profile[n-3]!=0xc0 || profile[n-2]!=0xc0 || profile[n-1]!=0xc0)return n;
        memcpy(profile+n-2,feature,sizeof(feature));
        profile[n+sizeof(feature)-2]=profile[n+sizeof(feature)-1]=0xc0;
        return n+sizeof(feature);
    }
    // Standard Sensor Report Interval feature for SPU/AOP motion only.
    // HID property calls may run on the consumer's workloop. Publish only;
    // the next SEE tick reads the interval without a cross-workloop call.
    IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override {
        if(!spuIntervalEnabled() || type!=kIOHIDReportTypeFeature || (options&255u)!=12u)
            return IOHIDDevice::getReport(report,type,options);
        if(!report || report->getLength()<5u)return kIOReturnBadArgument;
        uint8_t data[5]={12};
        OpdSensorFusion::putLe32(data+1,__atomic_load_n(&motionIntervalUs,__ATOMIC_RELAXED));
        return report->writeBytes(0,data,5)==5?kIOReturnSuccess:kIOReturnNoSpace;
    }
    IOReturn setReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override {
        if(!spuIntervalEnabled() || type!=kIOHIDReportTypeFeature || (options&255u)!=12u)
            return IOHIDDevice::setReport(report,type,options);
        uint8_t data[5];
        if(!report || report->getLength()<5u || report->readBytes(0,data,5)!=5 || data[0]!=12)
            return kIOReturnBadArgument;
        uint32_t us=0;
        memcpy(&us,data+1,4);
        // Zero releases a requested interval back to this service's default.
        us=!us?20000u:us<4000u?4000u:us>250000u?250000u:us;
        __atomic_store_n(&motionIntervalUs,us,__ATOMIC_RELAXED);
        static unsigned seen;
        const unsigned bit=1u<<motion;
        if(!(__atomic_fetch_or(&seen,bit,__ATOMIC_RELAXED)&bit))
            UNIXNU_FIX_LOG("Stage-1","Sensors","SPU interval feature motion=%u us=%u",motion,us);
        return kIOReturnSuccess;
    }
    IOReturn setProperties(OSObject *properties) override {
        if (motion) {
            if (OSDictionary *dict = OSDynamicCast(OSDictionary, properties)) {
                bool handled = false;
                if (OSNumber *ri = OSDynamicCast(OSNumber, dict->getObject("ReportInterval"))) {
                    uint32_t us = ri->unsigned32BitValue();
                    if(!us && spuIntervalEnabled())us=20000u;
                    if (us > 0 && us < 4000u) us = 4000u;
                    if (us > 250000u) us = 250000u;
                    if (us > 0) {
                        __atomic_store_n(&motionIntervalUs, us, __ATOMIC_RELAXED);
                        setProperty("ReportInterval", static_cast<unsigned long long>(us), 32);
                    }
                    handled = true;
                }
                if (OSNumber *bi = OSDynamicCast(OSNumber, dict->getObject("BatchInterval"))) {
                    setProperty("BatchInterval", bi->unsigned64BitValue(), 32);
                    handled = true;
                }
                if (OSNumber *ps = OSDynamicCast(OSNumber, dict->getObject("SensorPropertyPowerState"))) {
                    setProperty("SensorPropertyPowerState", ps->unsigned64BitValue(), 32);
                    handled = true;
                }
                if (OSNumber *rs = OSDynamicCast(OSNumber, dict->getObject("SensorPropertyReportingState"))) {
                    setProperty("SensorPropertyReportingState", rs->unsigned64BitValue(), 32);
                    handled = true;
                }
                if (handled) {
                    UNIXNU_FIX_LOG("Stage-1", "Sensors", "HID client config motion=%u reportIntervalUs=%u",
                        motion, __atomic_load_n(&motionIntervalUs, __ATOMIC_RELAXED));
                    motionNotify();
                    return kIOReturnSuccess;
                }
            }
        }
        return IOHIDDevice::setProperties(properties);
    }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if(!out)return kIOReturnBadArgument;
        if(!caiLegacyHid) {
            unsigned char profile[sizeof(touchDescriptor)+sizeof(caiButtonsDescriptor)];
            const size_t n=caiHidProfile(motion,touchOnly,touchEnabled,profile,sizeof(profile));
            const size_t length=withSpuInterval(profile,n,sizeof(profile));
            UNIXNU_FIX_LOG("Stage-1-REG", "Input",
                "profile=%lu capacity=%lu motion=%u touch=%u buttons=%u asleep=%u",
                (unsigned long)length, (unsigned long)sizeof(profile), motion, unsigned(touchOnly||touchEnabled),
                unsigned(!motion&&!touchOnly), unsigned(opd2404_gop_asleep()));
            if(!n) return kIOReturnBadArgument;
            *out=IOBufferMemoryDescriptor::withBytes(profile,length,kIODirectionNone);
            return *out?kIOReturnSuccess:kIOReturnNoMemory;
        }
        if(motion){
            unsigned char both[sizeof(descriptor)+sizeof(accelDescriptor)+sizeof(orientDescriptor)+sizeof(gyroDescriptor)+sizeof(magDescriptor)];
            const unsigned char *extra=motion==1?accelDescriptor:motion==2?orientDescriptor:motion==3?gyroDescriptor:magDescriptor;
            size_t n=motion==1?sizeof(accelDescriptor):motion==2?sizeof(orientDescriptor):motion==3?sizeof(gyroDescriptor):sizeof(magDescriptor);
            memcpy(both,descriptor,sizeof(descriptor));
            memcpy(both+sizeof(descriptor),extra,n);
            *out=IOBufferMemoryDescriptor::withBytes(both,sizeof(descriptor)+n,kIODirectionNone);
            return *out?kIOReturnSuccess:kIOReturnNoMemory;
        }
        unsigned char combined[sizeof(descriptor)+sizeof(touchDescriptor)];
        size_t size;
        if(touchOnly){size=sizeof(touchDescriptor);memcpy(combined,touchDescriptor,size);}
        else{
            size=sizeof(descriptor);memcpy(combined,descriptor,size);
            // Default: one device, keyboard collection first, digitizer second (the arrangement whose event driver
            // and user client attach on hardware); the separate digitizer device is the opt-in touch-split.
            if(touchEnabled){memcpy(combined+size,touchDescriptor,sizeof(touchDescriptor));size+=sizeof(touchDescriptor);}
        }
        *out=IOBufferMemoryDescriptor::withBytes(combined,size,kIODirectionNone);
        return *out?kIOReturnSuccess:kIOReturnNoMemory;
    }
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
    // The built-in display's container UUID, made as NativeLegacyDisplay::containerID makes it: FNV-1a of /chosen/unique-chip-id, then of
    // the label, twice; name-based version bits, RFC 4122 variant.
    void publishContainerID() {
        uint64_t seed=0;
        if(IORegistryEntry *chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane)) {
            OSData *id=OSDynamicCast(OSData,chosen->getProperty("unique-chip-id"));
            if(id && id->getLength()>=sizeof(seed))memcpy(&seed,id->getBytesNoCopy(),sizeof(seed));
            chosen->release();
        }
        static const char label[]="builtin-display-container";
        uint8_t u[16];uint64_t h=0xcbf29ce484222325ull;
        for(unsigned i=0;i<8;++i)h=(h^((seed>>(8*i))&0xff))*0x100000001b3ull;
        for(unsigned half=0;half<2;++half) {
            for(const char *c=label;*c;++c)h=(h^(uint8_t)*c)*0x100000001b3ull;
            h=(h^half)*0x100000001b3ull;
            for(unsigned i=0;i<8;++i)u[half*8+i]=(uint8_t)(h>>(8*i));
        }
        u[6]=(uint8_t)((u[6]&0x0f)|0x50);u[8]=(uint8_t)((u[8]&0x3f)|0x80);
        char text[37];
        snprintf(text,sizeof(text),"%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",u[0],u[1],u[2],u[3],u[4],u[5],u[6],u[7],
                 u[8],u[9],u[10],u[11],u[12],u[13],u[14],u[15]);
        setProperty("kUSBContainerID",text);
        // WindowServer's digitizer listener (WSHIDDisplayEventListener::handle_digitizer_added) reads the service's "displayUUID" string
        // and looks the display up by it; the framebuffer publishes the same UUID as IOMFBUUID (NativeLegacyDisplay). Without the
        // property: "digitizer service has no usable displayUUID property; treating as no digitizer added" (macOS run41).
        setProperty("displayUUID",text);
    }
#endif
    bool start(IOService *provider) override {
        inputLoop=IOWorkLoop::workLoop();if(!inputLoop)return false;
        // Request the normal generic HID event personality for this owned
        // keyboard. This is a matching property, not a client entitlement.
        if(!setProperty("HIDDefaultBehavior",true))return false;
        unsigned legacy=0;
        caiLegacyHid=PE_parse_boot_argn("cai-kbd-compat",&legacy,sizeof(legacy)) && legacy==1;
        unsigned touch=0;
        if (motion) {
            setProperty("Built-In", true);
            const uint32_t defInterval = (motion == 4) ? 50000u : 20000u;
            __atomic_store_n(&motionIntervalUs, defInterval, __ATOMIC_RELAXED);
            setProperty("ReportInterval", static_cast<unsigned long long>(defInterval), 32);
            if (motion == 4) {
                setProperty("name", "compass");
            }
            if (motion >= 5 && motion <= 8) {
                static const uint32_t kVendorUsage[4] = { 0xff0c0005u, 0xff0c0004u, 0xff0c0008u, 0xff0c0007u };
                if (OSNumber *vu = OSNumber::withNumber(kVendorUsage[motion - 5], 32)) {
                    if (OSArray *arr = OSArray::withObjects((const OSObject **)&vu, 1)) {
                        setProperty("PrimaryVendorUsages", arr);
                        arr->release();
                    }
                    vu->release();
                }
            }
            UNIXNU_FIX_LOG("Stage-1", "Sensors", "HID pre-register motion=%u compassName=%u intervalUs=%u",
                motion, unsigned(motion == 4), defInterval);
        }
        touchEnabled=!motion && PE_parse_boot_argn("touch-hid",&touch,sizeof(touch)) && touch==1;
        // DigitizerCollectionDispatch: IOHIDEventDriver (setDigitizerProperties) reads it up the service plane and then sends each
        // report's fingers as one digitizer collection with a child per finger. Without it a touch screen gets one event per finger,
        // and backboardd takes each as the whole touch set, so no two fingers are ever down together for UIKit (no pinch, no
        // multi-finger or system gestures).
        if(touchOnly||touchEnabled){setProperty("Built-In",true);setProperty("DisplayIntegrated",true);setProperty("DigitizerCollectionDispatch",true);}
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
        // macOS: WindowServer ties a digitizer to the display whose container ID equals the digitizer's kUSBContainerID (a UUID string,
        // read up the service plane as from a USB device); the built-in display publishes that ID in its EDID (NativeLegacyDisplay.cpp).
        if(touchOnly||touchEnabled)publishContainerID();
#else
        if(!caiLegacyHid && (touchOnly || touchEnabled)) {
            char text[37];caiPanelIdentity(text);
            const bool linked=!getProperty("displayUUID") && setProperty("displayUUID",text);
            // Keep IOHID's complete DeviceUsagePairs, including the button collection.
            const bool page=setProperty("DeviceUsagePage",(unsigned long long)0x0d,32);
            const bool usage=setProperty("DeviceUsage",(unsigned long long)4,32);
            IOLog("cai-link: device=1 linked=%u usage=%u\n",unsigned(linked),unsigned(page&&usage));
        }
#endif
        if(!IOHIDDevice::start(provider)) {
            UNIXNU_FIX_LOG("Stage-1-REG", "Input", "IOHIDDevice start failed motion=%u", motion);
            return false;
        }
        IOLog("cai-input: profile=%u motion=%u screen=%u buttons=%u ready=1\n",
              unsigned(!caiLegacyHid),motion,unsigned(touchOnly||touchEnabled),unsigned(!motion&&!touchOnly));
        timer=IOTimerEventSource::timerEventSource(this,tick);
        if(!timer || inputLoop->addEventSource(timer)!=kIOReturnSuccess) {
            OSSafeReleaseNULL(timer);IOHIDDevice::stop(provider);return false;
        }
        if(touchOnly||touchEnabled) {
            if(&native_touch_set_sink)native_touch_set_sink(&NativeHidInput::r5Notify,this);
        }
        if(!motion && !touchOnly && &native_buttons_set_sink){
            caiVolumeStart(provider);
            native_buttons_set_sink(&NativeHidInput::buttonsNotify,this);
        }
        if (!motion) UNIXNU_FIX_LOG("Stage-1-REG", "Input", "sinks touch=%u keys=%u asleep=%u",
            unsigned((touchOnly||touchEnabled) && &native_touch_set_sink),
            unsigned(!touchOnly && &native_buttons_set_sink), unsigned(opd2404_gop_asleep()));
        setProperty("OfflineInputProbe",true);
        native_hid_input_observed(2,0);
        if(motion){
            auto *lock=motionLock();
            motionStopping=false;
            motionArmed=true;
            if(!lock || timer->setTimeoutMS(1000)!=kIOReturnSuccess){
                inputLoop->removeEventSource(timer);OSSafeReleaseNULL(timer);
                IOHIDDevice::stop(provider);return false;
            }
            IOLockLock(lock);
            caiTargets[motion-1]=this;
            IOLockUnlock(lock);
            motionNotify(); // Also cover expiry during a delayed start.
            return true;
        }
        timer->setTimeoutMS(1000);return true;
    }
    void stop(IOService *provider) override {
        if(motion && timer){
            auto *lock=motionLock();
            IOLockLock(lock);
            if(caiTargets[motion-1]==this)caiTargets[motion-1]=nullptr;
            IOLockUnlock(lock);
            inputLoop->runAction(&NativeHidInput::stopMotion,this);
        }
        if((touchOnly||touchEnabled) && &native_touch_set_sink)native_touch_set_sink(nullptr,nullptr);
        if(!motion && !touchOnly && &native_buttons_set_sink)native_buttons_set_sink(nullptr,nullptr);
        if(timer){
            if(!motion)timer->cancelTimeout();
            inputLoop->removeEventSource(timer);OSSafeReleaseNULL(timer);
        }
        IOHIDDevice::stop(provider);
    }
    void free() override {OSSafeReleaseNULL(inputLoop);IOHIDDevice::free();}
};
OSDefineMetaClassAndStructors(NativeHidInput,IOHIDDevice)
// Called from sensorsThread after the QRTR ring lock has been released.
extern "C" void cai_motion_sample_at(unsigned sensor,const int32_t *xyz,uint32_t seq,uint32_t sampleEpoch){
    if(sensor>=3 || !xyz)return;
    IOLock *lock=motionLock();
    if(!lock)return;
    NativeHidInput *targets[2]={};
    const unsigned first=sensor==0?0:sensor+1;
    const unsigned count=sensor==0?2:1;
    IOLockLock(lock);
    if(sampleEpoch!=cai_pose_epoch()){IOLockUnlock(lock);return;}
    auto &frame=caiFrames[sensor];
    frame.sampled=mach_absolute_time();
    frame.epoch=sampleEpoch;
    ++frame.version; // SEE sequence numbers can restart on reconnect.
    if(sensor==0)frame.packed=CaiMotion::pack(xyz,false,seq);
    else for(unsigned i=0;i<3;++i)frame.xyz[i]=xyz[i];
    for(unsigned i=0;i<count;++i){
        targets[i]=caiTargets[first+i];
        if(targets[i])targets[i]->retain();
    }
    IOLockUnlock(lock);
    // Never enter a workloop with the publication lock held.
    for(auto *target:targets)if(target){
        target->motionNotify();
        target->release();
    }
}
extern "C" void cai_fusion_sample_at(unsigned idx, const int32_t *valMilli, const uint32_t *valBits,
                                  unsigned count, unsigned status, uint32_t sampleEpoch) {
    if (!valMilli || !valBits || count == 0) return;
    IOLock *lock = motionLock();
    if (!lock) return;
    NativeHidInput *targets[4] = {};
    bool notify = false;
    bool logFallback = false;
    bool traceGyro=false;
    IOLockLock(lock);
    if(sampleEpoch!=cai_pose_epoch()){IOLockUnlock(lock);return;}
    caiFusion.begin(sampleEpoch);
    const uint64_t nowTicks = mach_absolute_time();
    if (idx == 1 && count >= 3) { // kSensAccel
        caiFusion.accelTick=nowTicks;
        if(!CaiFusionState::recent(caiFusion.gameTick,nowTicks))caiFusion.hasSeeGameRv=false;
        if(caiFusion.hasSeeRotv && !CaiFusionState::recent(caiFusion.rotvTick,nowTicks)){
            caiFusion.hasSeeRotv=false;
            caiFusion.magCalAcc=-1;
            caiFusion.headingAccDegBits=0xbf800000u;
        }
        for (unsigned i = 0; i < 3; ++i) {
            caiFusion.accelMilli[i] = valMilli[i];
            caiFusion.accelGBits[i] = OpdSensorFusion::seeAccelToGBits(valMilli[i]);
        }
        caiFusion.hasAccel = true;
        caiFusion.sampledTicks = nowTicks;
        if (!caiFusion.hasSeeGameRv) {
            OpdSensorFusion::fallbackQuaternionBits(caiFusion.accelMilli, caiFusion.magMilli, false, caiFusion.gameQuatBits);
            if (!caiFusion.fallbackLogged) { caiFusion.fallbackLogged = true; logFallback = true; }
        }
        if (!caiFusion.hasSeeRotv) {
            OpdSensorFusion::fallbackQuaternionBits(caiFusion.accelMilli, caiFusion.magMilli, caiFusion.hasMag, caiFusion.rotvQuatBits);
        }
        ++caiFusion.version;
        notify = true;
    } else if (idx == 2 && count >= 3) { // kSensGyro
        static unsigned logged;
        unsigned moving=0;
        for(unsigned i=0;i<3;++i) {
            caiFusion.gyroRadBits[i]=valBits[i];
            if(valMilli[i]>500 || valMilli[i]<-500) moving|=2u<<i;
        }
        traceGyro=((1u|moving)&~logged)!=0;
        logged|=1u|moving;
        caiFusion.gyroTicks=nowTicks;
        ++caiFusion.gyroVersion;
        notify=true;
    } else if (idx == 3 && count >= 3) { // kSensMag
        for (unsigned i = 0; i < 3; ++i) {
            caiFusion.magMilli[i] = valMilli[i];
            caiFusion.magUtBits[i] = valBits[i];
        }
        caiFusion.hasMag = true;
        caiFusion.magTick=nowTicks;
        if (!caiFusion.hasSeeRotv)
            caiFusion.magCalAcc = status>=1 && status<=3 ? static_cast<int8_t>(status-1) : -1;
        if (!caiFusion.hasSeeRotv && caiFusion.hasAccel) {
            OpdSensorFusion::fallbackQuaternionBits(caiFusion.accelMilli, caiFusion.magMilli, true, caiFusion.rotvQuatBits);
            caiFusion.sampledTicks = nowTicks;
            ++caiFusion.version;
            notify = true;
        }

    } else if (idx == 5 && count >= 3) { // Publish a complete bias and its status together.
        for (unsigned i=0;i<3;++i)caiFusion.magBiasBits[i]=valBits[i];
        caiFusion.magCalAcc = status>=1 && status<=3 ? static_cast<int8_t>(status-1) : -1;
    } else if (idx == 6 && count >= 4) { // kSensGameRv (qx, qy, qz, qw)
        for (unsigned i = 0; i < 4; ++i) caiFusion.gameQuatBits[i] = valBits[i];
        caiFusion.hasSeeGameRv = true;
        caiFusion.gameTick=nowTicks;
        caiFusion.sampledTicks = nowTicks;
        ++caiFusion.version;
        notify = true;
    } else if (idx == 7 && count >= 4) { // kSensRotv (qx, qy, qz, qw [, heading_acc_rad])
        for (unsigned i = 0; i < 4; ++i) caiFusion.rotvQuatBits[i] = valBits[i];
        if (!caiFusion.hasSeeGameRv) {
            for (unsigned i = 0; i < 4; ++i) caiFusion.gameQuatBits[i] = valBits[i];
        }
        if (count >= 5 && valMilli[4] > 0) {
            // Convert milliradians -> degrees: mrad * 180 / (1000 * pi) = mrad * 180 / 3142
            const int64_t degMilli = (static_cast<int64_t>(valMilli[4]) * 180000ll) / 3142ll;
            caiFusion.headingAccDegBits = degMilli<=INT32_MAX ? OpdSensorFusion::milliToFloat32Bits(static_cast<int32_t>(degMilli)) : 0xbf800000u;
        }
        if (count < 5 || valMilli[4] <= 0) caiFusion.headingAccDegBits=0xbf800000u;
        caiFusion.magCalAcc = (status>=1 && status<=3) ? static_cast<int8_t>(status-1) : -1;
        caiFusion.hasSeeRotv = true;
        caiFusion.rotvTick=nowTicks;
        caiFusion.sampledTicks = nowTicks;
        ++caiFusion.version;
        notify = true;
    }
    if (notify) {
        for (unsigned i = 0; i < 4; ++i) {
            if((idx==2)!=(i==3))continue;
            targets[i] = caiTargets[4 + i];
            if (targets[i]) targets[i]->retain();
        }
    }
    static unsigned emitted;
    const bool sample=(idx==3 && count>=3) || ((idx==6 || idx==7) && count>=4);
    const bool first=sample && !(emitted & (1u<<idx));
    if(first) emitted|=1u<<idx;
    IOLockUnlock(lock);
    if(traceGyro) UNIXNU_FIX_LOG("Stage-R3","Gyro",
      "xyz SEE_f32_rad_s=%08x,%08x,%08x mrad_s=%d,%d,%d report6_mdps=%d,%d,%d status=%u",
      valBits[0],valBits[1],valBits[2],valMilli[0],valMilli[1],valMilli[2],
      r3MilliDps(valMilli[0]),r3MilliDps(valMilli[1]),r3MilliDps(valMilli[2]),status);
    if(first) UNIXNU_FIX_LOG("Stage-R2","Motion","SEE slot=%u count=%u status=%u milli=%d,%d,%d w=%d",
        idx,count,status,valMilli[0],valMilli[1],valMilli[2],count>3 ? valMilli[3] : 0);
    if (logFallback) {
        UNIXNU_FIX_FALLBACK("Stage-1", "Sensors", "NativeHidInput:cai_fusion_sample",
            "using in-kernel fixed-point ENU quaternion until SEE game_rv/rotv SUID streams");
    }
    if (notify) {
        for (auto *t : targets) {
            if (t) {
                t->motionNotify();
                t->release();
            }
        }
    }
}
extern "C" void cai_motion_sample(unsigned sensor,const int32_t *xyz,uint32_t seq){
    cai_motion_sample_at(sensor,xyz,seq,cai_pose_epoch());
}
extern "C" void cai_fusion_sample(unsigned idx, const int32_t *valMilli, const uint32_t *valBits,
                                  unsigned count, unsigned status) {
    cai_fusion_sample_at(idx,valMilli,valBits,count,status,cai_pose_epoch());
}
extern "C" IOService *native_hid_input_allocate(void) {return new NativeHidInput;}
extern "C" IOService *native_hid_touch_allocate(void) {NativeHidInput *device=new NativeHidInput;if(device)device->setTouchOnly();return device;}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Native macOS Ambient Light Sensor HID device fed by the SM8650 ADSP SEE TCS3701 driver.
// Matches stock AppleHIDALSService.kext (AppleUSBALSService) -> AppleHIDALS.plugin -> corebrightnessd.
class PadAlsHid : public IOHIDDevice {
    OSDeclareDefaultStructors(PadAlsHid)
    IOWorkLoop *loop = nullptr;
    uint32_t latestMlux = 0;
    uint32_t reportIntervalUs = 250000u;
    uint8_t sensorState = 2u;     // Ready
    uint8_t powerState = 2u;      // D0 Full Power
    uint8_t reportingState = 2u;  // All Events
    bool hasSample = false;
public:
    uint32_t reports = 0, errors = 0, featureGets = 0, featureSets = 0;

    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("I2C"); }
    OSString *newManufacturerString() const override { return OSString::withCString("Apple Inc."); }
    OSString *newProductString() const override { return OSString::withCString("OPD2404 Ambient Light Sensor"); }
    OSNumber *newVendorIDNumber() const override { return OSNumber::withNumber(0x05acu, 32); }
    OSNumber *newProductIDNumber() const override { return OSNumber::withNumber(0x8650u, 32); }
    OSNumber *newVersionNumber() const override { return OSNumber::withNumber(0x0100u, 32); }
    OSNumber *newLocationIDNumber() const override { return OSNumber::withNumber(0x02000041u, 32); }

    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) return kIOReturnBadArgument;
        // Standard HID Sensor Ambient Light descriptor (Usage Page 0x20, Usage 0x41).
        // Illuminance (0x04D1): Logical 0..100000000 (mlux), Physical 0..100000 (lux), UnitExp 0
        // -> resolution = 1000.0 so AppleUSBALS::retrieveScaledValue yields exact mlux / 1000.0 lux.
        static const uint8_t bytes[] = {
            0x05, 0x20,                         // Usage Page (Sensor)
            0x09, 0x41,                         // Usage (Light: Ambient Light)
            0xa1, 0x01,                         // Collection (Application)
            0x85, 0x01,                         //   Report ID (1)
            0x0a, 0x01, 0x02,                   //   Usage (Sensor State = 0x0201)
            0x15, 0x00, 0x25, 0x06,             //   Logical Min (0), Max (6)
            0x75, 0x08, 0x95, 0x01,             //   Report Size (8), Count (1)
            0xb1, 0x02,                         //   Feature (Data, Var, Abs)
            0x0a, 0x0e, 0x03,                   //   Usage (Report Interval = 0x030E)
            0x15, 0x00, 0x27, 0x80, 0x96, 0x98, 0x00, // Logical Min (0), Max (10000000)
            0x75, 0x20, 0x95, 0x01,             //   Report Size (32), Count (1)
            0xb1, 0x02,                         //   Feature (Data, Var, Abs)
            0x0a, 0x19, 0x03,                   //   Usage (Power State = 0x0319)
            0x15, 0x00, 0x25, 0x06,             //   Logical Min (0), Max (6)
            0x75, 0x08, 0x95, 0x01,             //   Report Size (8), Count (1)
            0xb1, 0x02,                         //   Feature (Data, Var, Abs)
            0x0a, 0x16, 0x03,                   //   Usage (Reporting State = 0x0316)
            0x15, 0x00, 0x25, 0x06,             //   Logical Min (0), Max (6)
            0x75, 0x08, 0x95, 0x01,             //   Report Size (8), Count (1)
            0xb1, 0x02,                         //   Feature (Data, Var, Abs)
            0x0a, 0x30, 0x08,                   //   Usage (Connection Type: PC Integrated = 0x0830)
            0x15, 0x00, 0x25, 0x01,             //   Logical Min (0), Max (1)
            0x75, 0x08, 0x95, 0x01,             //   Report Size (8), Count (1)
            0xb1, 0x02,                         //   Feature (Data, Var, Abs)
            0x06, 0x15, 0xff,                   //   Usage Page (Apple Sensor Vendor = 0xFF15)
            0x0a, 0x01, 0x01,                   //   Usage (Sensor Location: Front/Display = 0x0101)
            0x15, 0x00, 0x25, 0x01,             //   Logical Min (0), Max (1)
            0x75, 0x08, 0x95, 0x01,             //   Report Size (8), Count (1)
            0xb1, 0x02,                         //   Feature (Data, Var, Abs)
            0x05, 0x20,                         //   Usage Page (Sensor = 0x20)
            0x0a, 0xd1, 0x04,                   //   Usage (Light Illuminance = 0x04D1)
            0x15, 0x00,                         //   Logical Min (0)
            0x27, 0x00, 0xe1, 0xf5, 0x05,       //   Logical Max (100000000 mlux)
            0x35, 0x00,                         //   Physical Min (0)
            0x47, 0xa0, 0x86, 0x01, 0x00,       //   Physical Max (100000 lux)
            0x55, 0x00,                         //   Unit Exponent (0)
            0x75, 0x20, 0x95, 0x01,             //   Report Size (32), Count (1)
            0x81, 0x02,                         //   Input (Data, Var, Abs)
            0xc0                                // End Collection
        };
        *out = IOBufferMemoryDescriptor::withBytes(bytes, sizeof(bytes), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }

    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        return loop &&
               setProperty("Built-In", true) &&
               setProperty("SensorLocation", 0ULL, 32u) &&
               IOHIDDevice::start(provider);
    }

    void free() override {
        OSSafeReleaseNULL(loop);
        IOHIDDevice::free();
    }

    IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override {
        (void)options;
        if (!report) return kIOReturnBadArgument;
        if (type == kIOHIDReportTypeFeature) {
            const uint32_t iv = __atomic_load_n(&reportIntervalUs, __ATOMIC_RELAXED);
            const uint8_t buf[10] = {
                1u,
                __atomic_load_n(&sensorState, __ATOMIC_RELAXED),
                uint8_t(iv), uint8_t(iv >> 8), uint8_t(iv >> 16), uint8_t(iv >> 24),
                __atomic_load_n(&powerState, __ATOMIC_RELAXED),
                __atomic_load_n(&reportingState, __ATOMIC_RELAXED),
                1u, // Connection Type: PC Integrated (0x0830) -> Built-In = 1
                1u, // Location: Front/Display (0xFF15/0x0101)
            };
            const size_t n = report->getLength() < sizeof(buf) ? report->getLength() : sizeof(buf);
            if (report->writeBytes(0, buf, n) != n) return kIOReturnNoSpace;
            __atomic_fetch_add(&featureGets, 1u, __ATOMIC_RELAXED);
            return kIOReturnSuccess;
        }
        if (type == kIOHIDReportTypeInput) {
            const uint32_t v = __atomic_load_n(&latestMlux, __ATOMIC_RELAXED);
            const uint8_t buf[5] = {
                1u, uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24),
            };
            const size_t n = report->getLength() < sizeof(buf) ? report->getLength() : sizeof(buf);
            if (report->writeBytes(0, buf, n) != n) return kIOReturnNoSpace;
            return kIOReturnSuccess;
        }
        return kIOReturnUnsupported;
    }

    IOReturn setReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override {
        (void)options;
        if (type != kIOHIDReportTypeFeature || !report) return kIOReturnUnsupported;
        uint8_t buf[8]{};
        const size_t n = report->getLength() < sizeof(buf) ? report->getLength() : sizeof(buf);
        if (n >= 8u && report->readBytes(0, buf, 8u) == 8u && buf[0] == 1u) {
            __atomic_store_n(&sensorState, buf[1], __ATOMIC_RELAXED);
            const uint32_t iv = uint32_t(buf[2]) | (uint32_t(buf[3]) << 8) |
                                (uint32_t(buf[4]) << 16) | (uint32_t(buf[5]) << 24);
            if (iv > 0u && iv <= 10000000u)
                __atomic_store_n(&reportIntervalUs, iv, __ATOMIC_RELAXED);
            __atomic_store_n(&powerState, buf[6], __ATOMIC_RELAXED);
            __atomic_store_n(&reportingState, buf[7], __ATOMIC_RELAXED);
        }
        __atomic_fetch_add(&featureSets, 1u, __ATOMIC_RELAXED);
        return kIOReturnSuccess;
    }

    IOReturn publishMlux(uint32_t mlux) {
        if (!loop) return kIOReturnNotReady;
        __atomic_store_n(&latestMlux, mlux, __ATOMIC_RELEASE);
        return loop->runAction([](OSObject *owner, void *arg0, void *, void *, void *) -> IOReturn {
            auto *self = static_cast<PadAlsHid *>(owner);
            const uint32_t v = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg0));
            const uint8_t payload[5] = {
                1u, uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24),
            };
            auto *rep = IOBufferMemoryDescriptor::withBytes(payload, sizeof(payload), kIODirectionNone);
            if (!rep) {
                __atomic_fetch_add(&self->errors, 1u, __ATOMIC_RELAXED);
                return kIOReturnNoMemory;
            }
            const IOReturn rc = self->handleReport(rep, kIOHIDReportTypeInput, 0);
            rep->release();
            if (rc == kIOReturnSuccess) {
                self->hasSample = true;
                __atomic_fetch_add(&self->reports, 1u, __ATOMIC_RELAXED);
            } else {
                __atomic_fetch_add(&self->errors, 1u, __ATOMIC_RELAXED);
            }
            return rc;
        }, this, reinterpret_cast<void *>(static_cast<uintptr_t>(mlux)), nullptr, nullptr);
    }

    uint32_t currentMlux() const { return __atomic_load_n(&latestMlux, __ATOMIC_ACQUIRE); }
};
OSDefineMetaClassAndStructors(PadAlsHid, IOHIDDevice)

static PadAlsHid *padAlsHid;

extern "C" void opd2404_als_start(IOService *provider)
{
    if (__atomic_load_n(&padAlsHid, __ATOMIC_ACQUIRE)) return;
    auto *als = new PadAlsHid;
    if (!als) return;
    const bool attached = als->init() && als->attach(provider);
    if (attached && als->start(provider)) {
        __atomic_store_n(&padAlsHid, als, __ATOMIC_RELEASE);
    } else {
        if (attached) als->detach(provider);
        als->release();
    }
}

extern "C" void opd2404_als_hid_update(int32_t mlux)
{
    if (opd2404_gop_asleep()) return;
    auto *als = __atomic_load_n(&padAlsHid, __ATOMIC_ACQUIRE);
    if (!als) return;
    uint32_t clamped = mlux <= 0 ? 0u : static_cast<uint32_t>(mlux);
    if (clamped > 100000000u) clamped = 100000000u;
    (void)als->publishMlux(clamped);
}

extern "C" void opd2404_als_hid_stats(uint32_t *started, uint32_t *reports, uint32_t *errors,
                                      uint32_t *gets, uint32_t *sets, uint32_t *lastMlux)
{
    auto *als = __atomic_load_n(&padAlsHid, __ATOMIC_ACQUIRE);
    if (started) *started = als ? 1u : 0u;
    if (reports) *reports = als ? __atomic_load_n(&als->reports, __ATOMIC_RELAXED) : 0u;
    if (errors) *errors = als ? __atomic_load_n(&als->errors, __ATOMIC_RELAXED) : 0u;
    if (gets) *gets = als ? __atomic_load_n(&als->featureGets, __ATOMIC_RELAXED) : 0u;
    if (sets) *sets = als ? __atomic_load_n(&als->featureSets, __ATOMIC_RELAXED) : 0u;
    if (lastMlux) *lastMlux = als ? als->currentMlux() : 0u;
}

extern "C" void cai_motion_start(IOService *provider){
    for(unsigned i=0;i<8;++i){
        auto *device=new NativeHidInput;
        if(!device)continue;
        device->setMotion(i+1);
        const bool attached=device->init() && device->attach(provider);
        if(attached && device->start(provider)){caiHid[i][0]=1;continue;}
        if(attached)device->detach(provider);
        device->release();
    }
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Keep the absolute desktop pointer on its own Mouse-only IOHIDDevice so
// AppleUserHIDDrivers matches the Mouse/Pointer personality rather than the
// Keyboard/System-Control personality (DeviceUsage=128). System Wake Up lives
// on a separate PadSystemWake device.
class PadTouchPointer : public IOHIDDevice {
    OSDeclareDefaultStructors(PadTouchPointer)
    IOWorkLoop *loop = nullptr;
public:
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("SPI"); }
    OSString *newProductString() const override { return OSString::withCString("OPD2404 panel pointer"); }

    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) return kIOReturnBadArgument;
        static const uint8_t bytes[] = {
            0x05,0x01, 0x09,0x02, 0xa1,0x01, 0x85,0x01, // Mouse, report 1
            0x09,0x01, 0xa1,0x00,                       // Pointer
            0x05,0x09, 0x09,0x01, 0x15,0x00, 0x25,0x01,
            0x75,0x01, 0x95,0x01, 0x81,0x02,             // left button
            0x75,0x07, 0x81,0x03,                       // padding
            0x05,0x01, 0x09,0x30, 0x09,0x31, 0x15,0x00, 0x26,0xff,0x7f,
            0x75,0x10, 0x95,0x02, 0x81,0x02, 0xc0,0xc0  // absolute X and Y
        };
        *out = IOBufferMemoryDescriptor::withBytes(bytes, sizeof(bytes), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        return loop && setProperty("Built-In", true) && setProperty("HIDDefaultBehavior", true)
            && IOHIDDevice::start(provider);
    }
    void free() override {
        OSSafeReleaseNULL(loop);
        IOHIDDevice::free();
    }
    IOReturn send(const uint8_t *data, size_t length) {
        auto *report = IOBufferMemoryDescriptor::withBytes(data, length, kIODirectionNone);
        if (!report) return kIOReturnNoMemory;
        const IOReturn result = handleReport(report, kIOHIDReportTypeInput, 0);
        report->release();
        return result;
    }
};
OSDefineMetaClassAndStructors(PadTouchPointer, IOHIDDevice)


// SPDX-License-Identifier: BSD-2-Clause-Patent
// The integrated NT36532 digitizer has its own pen transducer beside the fingers.
class PadPanelPen : public PadTouchPointer {
    OSDeclareDefaultStructors(PadPanelPen)
    uint8_t last[10] = {1};
public:
    OSString *newProductString() const override { return OSString::withCString("OPD2404 NT36532 pen"); }
    bool start(IOService *provider) override {
        return setProperty("DisplayIntegrated", true) && PadTouchPointer::start(provider);
    }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) return kIOReturnBadArgument;
        static const uint8_t bytes[] = {
            0x05,0x0d, 0x09,0x02, 0xa1,0x01, 0x85,0x01, // Digitizers/Pen, report 1
            0x09,0x20, 0xa1,0x00,                       // Stylus physical collection
            0x09,0x42, 0x09,0x32, 0x09,0x44, 0x09,0x5a, // tip, in range, two barrel switches
            0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x04, 0x81,0x02,
            0x81,0x03,                                   // four padding bits
            0x05,0x01, 0x09,0x30, 0x26,0x2f,0x75,       // X 0..29999
            0x75,0x10, 0x95,0x01, 0x81,0x02,
            0x09,0x31, 0x26,0xcf,0x52, 0x81,0x02,       // Y 0..21199
            0x05,0x0d, 0x09,0x30, 0x26,0xff,0x3f, 0x81,0x02, // tip pressure 0..16383
            0x09,0x3d, 0x09,0x3e, 0x15,0xc4, 0x25,0x3c, // X/Y tilt -60..60 degrees
            0x35,0xc4, 0x45,0x3c, 0x65,0x14, 0x75,0x08, 0x95,0x02, 0x81,0x02,
            0xc0,0xc0
        };
        *out = IOBufferMemoryDescriptor::withBytes(bytes, sizeof(bytes), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    void publish(const uint8_t (&report)[10]) {
        if (!memcmp(report, last, sizeof(last))) return;
        if (send(report, sizeof(last)) == kIOReturnSuccess) {
            memcpy(last, report, sizeof(last));
            __atomic_add_fetch(&reports, 1u, __ATOMIC_RELAXED);
        } else __atomic_add_fetch(&errors, 1u, __ATOMIC_RELAXED);
    }
    void leaveRange() {
        if (!last[1]) return;
        const uint8_t lift[] = {1, 0, last[2], last[3], last[4], last[5], 0, 0, 0, 0};
        publish(lift);
    }
    unsigned reports = 0, errors = 0;
};
OSDefineMetaClassAndStructors(PadPanelPen, PadTouchPointer)

static PadPanelPen *panelPen;

extern "C" void opd2404_pen_start(IOService *provider)
{
    auto *pen = new PadPanelPen;
    if (!pen) return;
    const bool attached = pen->init() && pen->attach(provider);
    if (attached && pen->start(provider)) {
        __atomic_store_n(&panelPen, pen, __ATOMIC_RELEASE);
    } else {
        if (attached) pen->detach(provider);
        pen->release();
    }
}

extern "C" void opd2404_pen_reset()
{
    if (panelPen) panelPen->leaveRange();
}

extern "C" void opd2404_pen_frame(const uint8_t *p)
{
    if (!panelPen || (p[0] != 1 && p[0] != 0xff)) return;
    uint8_t sum = 0;
    for (unsigned i = 0; i < 14; ++i) sum += p[i];
    if (sum) return;
    const unsigned pressure = (unsigned(p[5]) << 8) | p[6];
    if (p[0] == 0xff || (!pressure && !p[9] && !p[10])) {
        panelPen->leaveRange();
        return;
    }
    const unsigned x = (unsigned(p[1]) << 8) | p[2], y = (unsigned(p[3]) << 8) | p[4];
    const int tiltX = int8_t(p[7]), tiltY = int8_t(p[8]);
    if (x >= 21200 || y >= 30000 || pressure >= 16384 ||
        tiltX < -60 || tiltX > 60 || tiltY < -60 || tiltY > 60) return;
    const unsigned desktopY = 21199 - x;
    const uint8_t flags = uint8_t(2 | (pressure != 0) | ((p[11] & 3) << 2));
    const uint8_t report[] = {1, flags, uint8_t(y), uint8_t(y >> 8),
        uint8_t(desktopY), uint8_t(desktopY >> 8), p[6], p[5], uint8_t(tiltY), uint8_t(-tiltX)};
    panelPen->publish(report);
}

extern "C" void opd2404_pen_stats(unsigned *reports, unsigned *errors)
{
    auto *pen = __atomic_load_n(&panelPen, __ATOMIC_ACQUIRE);
    *reports = pen ? __atomic_load_n(&pen->reports, __ATOMIC_RELAXED) : 0;
    *errors = pen ? __atomic_load_n(&pen->errors, __ATOMIC_RELAXED) : 0;
}

extern "C" bool cai_pen_ready() {
    return __atomic_load_n(&panelPen,__ATOMIC_ACQUIRE)!=nullptr;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLocks.h>
#include <sys/errno.h>
// SPDX-License-Identifier: BSD-2-Clause-Patent


// Board transport between the WCN7850 HOGP client and its IOHIDDevice.
enum {
    kPadCoverDetach = 2, kPadCoverBattery = 6, kPadCoverAttachMap = 7, kPadCoverInput = 8,
    kPadCoverAttachNative = 9, kPadCoverTrackpad = 10,
    kPadCoverSerialBytes = 17, kPadCoverMaxMap = 512, kPadCoverMaxInput = 512,
    kPadCoverCommandBytes = 1 + kPadCoverSerialBytes + kPadCoverMaxMap
};

extern "C" IOReturn opd2404_pogo_uart_write(void *, void *, const uint8_t *, unsigned);
extern "C" void opd2404_pogo_wireless_pad_update(IOService *, const uint8_t *, size_t);
extern "C" int opd2404_backlight_step(int) __attribute__((weak_import));

class PadPogoTrackpadHid : public IOHIDDevice {
    OSDeclareDefaultStructors(PadPogoTrackpadHid)
    IOWorkLoop *loop=nullptr;
public:
    bool isMtEnabled() const {return false;}
    IOWorkLoop *getWorkLoop() const override{return loop;}
    OSString *newTransportString() const override{return OSString::withCString("Serial");}
    OSString *newProductString() const override{return OSString::withCString("OnePlus Pad Pro Trackpad");}
    OSNumber *newVendorIDNumber() const override{return OSNumber::withNumber(0x22d9,32);}
    OSNumber *newProductIDNumber() const override{return OSNumber::withNumber(0x3869,32);}
    bool start(IOService *parent) override {
        loop=IOWorkLoop::workLoop();
        return loop && setProperty("HIDDefaultBehavior",true) && IOHIDDevice::start(parent);
    }
    void free() override { OSSafeReleaseNULL(loop); IOHIDDevice::free(); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if(!out)return kIOReturnBadArgument;
        static constexpr uint8_t report[]={
            0x05,1,0x09,2,0xa1,1,0x85,2,0x09,1,0xa1,0,
            0x05,9,0x19,1,0x29,3,0x15,0,0x25,1,0x75,1,0x95,3,0x81,2,
            0x75,5,0x95,1,0x81,3,0x05,1,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7f,
            0x75,8,0x95,2,0x81,6,0x75,8,0x95,4,0x81,3,0xc0,0xc0
        };
        *out=IOBufferMemoryDescriptor::withBytes(report,sizeof(report),kIODirectionNone);
        return *out?kIOReturnSuccess:kIOReturnNoMemory;
    }
    bool submitReport(const uint8_t *bytes,size_t size) {
        if(!bytes || size!=8 || bytes[0]!=2)return false;
        auto *report=IOBufferMemoryDescriptor::withBytes(bytes,size,kIODirectionNone);
        if(!report)return false;
        IOReturn rc=handleReport(report,kIOHIDReportTypeInput,0);
        report->release();
        return rc==kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(PadPogoTrackpadHid, IOHIDDevice)
class PadPogoKeyboard : public IOHIDDevice {
    OSDeclareDefaultStructors(PadPogoKeyboard)
    IOWorkLoop *loop = nullptr;
    IOBufferMemoryDescriptor *wirelessMap = nullptr;
    bool wirelessMode = false;
    PadPogoTrackpadHid *trackpad = nullptr;
    IOLock *serialLock = nullptr;
    void *engine = nullptr, *direction = nullptr;
    int indicatorState = -1, touchpadDisabled = -1;
public:
    bool attachTrackpad(IOService *provider) {
        if (trackpad || wirelessMap) return trackpad != nullptr;
        auto *tp = new PadPogoTrackpadHid;
        if (!tp) return false;
        const bool attached = tp->init() && tp->attach(provider);
        if (attached && tp->start(provider)) {
            trackpad = tp;
            return true;
        }
        if (attached) tp->detach(provider);
        tp->release();
        return false;
    }
    void detachTrackpad() {
        if (!trackpad) return;
        trackpad->terminate();
        OSSafeReleaseNULL(trackpad);
    }
    PadPogoTrackpadHid *trackpadDevice() const { return trackpad; }
    bool isTouchpadDisabled() const {
        return __atomic_load_n(&touchpadDisabled, __ATOMIC_RELAXED) == 1;
    }
    bool openSerial(void *se, void *dir) {
        serialLock = IOLockAlloc();
        engine = se;
        direction = dir;
        return serialLock != nullptr;
    }
    void closeSerial() {
        IOLockLock(serialLock);
        engine = nullptr;
        direction = nullptr;
        IOLockUnlock(serialLock);
    }
    IOReturn sendSerial(const uint8_t *bytes, unsigned length) {
        IOLockLock(serialLock);
        IOReturn result = engine ? opd2404_pogo_uart_write(engine, direction, bytes, length) : kIOReturnOffline;
        IOLockUnlock(serialLock);
        return result;
    }
    void observeSync(const uint8_t *data, unsigned size) {
        if (size < 2 || data[1] != 2 || (data[0] != 1 && data[0] != 5)) return;
        if (data[0] == 5 && size >= 3) {
            IOLockLock(serialLock);
            const int previous = indicatorState;
            indicatorState = data[2];
            IOLockUnlock(serialLock);
            if (previous < 0 || ((previous ^ data[2]) & 1))
                setProperty("CaihongCapsLockIndicator", (data[2] & 1) != 0);
        }
        const unsigned index = data[0] == 5 ? 10 : 9;
        if (size > index && data[index] <= 1 && touchpadDisabled != data[index]) {
            __atomic_store_n(&touchpadDisabled, int(data[index]), __ATOMIC_RELAXED);
            setProperty("CaihongTouchpadDisabled", touchpadDisabled != 0);
        }
    }
    void setWirelessNative() { wirelessMode = true; }
    bool setWirelessMap(const uint8_t *data, size_t size) {
        wirelessMode = true;
        wirelessMap = IOBufferMemoryDescriptor::withBytes(data, size, kIODirectionNone);
        return wirelessMap != nullptr;
    }
    bool isWireless() const { return wirelessMode || wirelessMap != nullptr; }
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString(isWireless() ? "Bluetooth" : "Serial"); }
    OSString *newProductString() const override { return OSString::withCString("OnePlus Pad Pro Keyboard"); }
    OSNumber *newVendorIDNumber() const override { return OSNumber::withNumber(0x22d9, 32); }
    OSNumber *newProductIDNumber() const override { return OSNumber::withNumber(0x3869, 32); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) return kIOReturnBadArgument;
        if (wirelessMap) {
            wirelessMap->retain();
            *out = wirelessMap;
            return kIOReturnSuccess;
        }
        static const uint8_t descriptor[] = {
            0x05,0x01, 0x09,0x06, 0xa1,0x01, 0x85,0x01, // Generic Desktop / Keyboard, report 1
            0x05,0x07, 0x19,0xe0, 0x29,0xe7,
            0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02,
            0x75,0x08, 0x95,0x01, 0x81,0x03,        // reserved byte
            0x19,0x00, 0x2a,0xff,0x00, 0x26,0xff,0x00,
            0x95,0x06, 0x81,0x00,                    // six simultaneous usages
            0x05,0x08, 0x15,0x00, 0x25,0x01,        // LEDs, output report 1
            0x75,0x01, 0x95,0x01, 0x91,0x03,
            0x09,0x02, 0x91,0x02,                    // Caps Lock, bit 1
            0x95,0x06, 0x91,0x03, 0xc0,
            // Consumer Control (brightness/volume/media keys), report 3
            0x05,0x0c, 0x09,0x01, 0xa1,0x01, 0x85,0x03,
            0x15,0x00, 0x26,0xff,0x03, 0x19,0x00, 0x2a,0xff,0x03,
            0x75,0x10, 0x95,0x01, 0x81,0x00, 0xc0,
            // Generic Device Controls / Battery Strength (0..100%), report 4
            0x05,0x06, 0x09,0x01, 0xa1,0x01, 0x85,0x04,
            0x09,0x20, 0x15,0x00, 0x25,0x64,
            0x75,0x08, 0x95,0x01, 0x81,0x02, 0xc0
        };
        *out = IOBufferMemoryDescriptor::withBytes(descriptor, sizeof(descriptor), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override {
        if (serialLock && type == kIOHIDReportTypeOutput && (options & 0xff) == 1) {
            if (!report) return kIOReturnBadArgument;
            IOLockLock(serialLock);
            const int state = indicatorState;
            const bool connected = engine != nullptr;
            IOLockUnlock(serialLock);
            if (!connected) return kIOReturnOffline;
            if (state < 0) return kIOReturnNotReady;
            const uint8_t bytes[] = {1, uint8_t((state & 1) << 1)};
            return report->writeBytes(0, bytes, sizeof(bytes)) == sizeof(bytes) ? kIOReturnSuccess : kIOReturnNoSpace;
        }
        return kIOReturnUnsupported;
    }
    IOReturn setReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override {
        if (!serialLock || type != kIOHIDReportTypeOutput || (options & 0xff) != 1)
            return kIOReturnUnsupported;
        uint8_t output[2];
        if (!report || report->getLength() != sizeof(output) ||
            report->readBytes(0, output, sizeof(output)) != sizeof(output) || output[0] != 1)
            return kIOReturnBadArgument;
        IOLockLock(serialLock);
        IOReturn result = kIOReturnOffline;
        if (engine && indicatorState >= 0) {
            // The stock command leaves byte five zero and preserves mute and mic.
            const uint8_t cmd[] = {0x20, 6, 0x0d, 4, uint8_t((output[1] >> 1) & 1), 0,
                uint8_t((indicatorState >> 2) & 1),
                uint8_t((indicatorState >> 3) & 1)};
            result = opd2404_pogo_uart_write(engine, direction, cmd, sizeof(cmd));
        } else if (engine) {
            result = kIOReturnNotReady;
        }
        IOLockUnlock(serialLock);
        return result;
    }
    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        if (!loop) return false;
        // Each application collection gets its own IOHIDInterface and primary usage.
        if (!wirelessMap) setProperty("MultipleInterfaceEnabled", true);
        setProperty("HIDDefaultBehavior", true);
        setProperty("Accessory Category", "Keyboard");
        setProperty("HasBattery", true);
        if (!IOHIDDevice::start(provider)) return false;
        if (!wirelessMap) (void)attachTrackpad(provider);
        return true;
    }
    void stop(IOService *provider) override {
        detachTrackpad();
        IOHIDDevice::stop(provider);
    }
    void free() override {
        detachTrackpad();
        if (serialLock) IOLockFree(serialLock);
        OSSafeReleaseNULL(wirelessMap);
        OSSafeReleaseNULL(loop);
        IOHIDDevice::free();
    }
};
OSDefineMetaClassAndStructors(PadPogoKeyboard, IOHIDDevice)

extern "C" IOService *opd2404_pogo_attach(IOService *provider, void *se, void *dir,
                                          const uint8_t *sync, unsigned size)
{
    auto *keyboard = new PadPogoKeyboard;
    if (!keyboard) return nullptr;
    bool attached = keyboard->init() && keyboard->openSerial(se, dir) && keyboard->attach(provider);
    if (attached) keyboard->observeSync(sync, size);
    if (attached && keyboard->start(provider)) return keyboard;
    if (attached) {
        keyboard->closeSerial();
        keyboard->detach(provider);
    }
    keyboard->release();
    return nullptr;
}

extern "C" void opd2404_pogo_close(IOService *service)
{
    static_cast<PadPogoKeyboard *>(service)->closeSerial();
}

extern "C" IOReturn opd2404_pogo_send(IOService *service, const uint8_t *cmd, unsigned length)
{
    return static_cast<PadPogoKeyboard *>(service)->sendSerial(cmd, length);
}

extern "C" void opd2404_pogo_sync_status(IOService *service, const uint8_t *data, unsigned length)
{
    static_cast<PadPogoKeyboard *>(service)->observeSync(data, length);
}

static bool pogoSubmit(IOService *service, const uint8_t *bytes, size_t size)
{
    auto *report = IOBufferMemoryDescriptor::withBytes(bytes, size, kIODirectionNone);
    if (!report) return false;
    IOReturn status = static_cast<PadPogoKeyboard *>(service)->handleReport(report, kIOHIDReportTypeInput, 0);
    report->release();
    return status == kIOReturnSuccess;
}

extern "C" bool opd2404_pogo_touch_report(IOService *service, const uint8_t *report, size_t size)
{
    if (!service) return false;
    auto *tp = static_cast<PadPogoKeyboard *>(service)->trackpadDevice();
    return tp ? tp->submitReport(report, size) : false;
}

extern "C" bool opd2404_pogo_mt_enabled(IOService *service)
{
    if (!service) return false;
    auto *tp = static_cast<PadPogoKeyboard *>(service)->trackpadDevice();
    return tp ? tp->isMtEnabled() : false;
}

extern "C" bool opd2404_pogo_touchpad_disabled(IOService *service)
{
    return service ? static_cast<PadPogoKeyboard *>(service)->isTouchpadDisabled() : false;
}

extern "C" bool opd2404_pogo_keys(IOService *service, const uint8_t *keys)
{
    uint8_t report[9] = {1};
    memcpy(report + 1, keys, 8);
    return pogoSubmit(service, report, sizeof(report));
}

extern "C" bool opd2404_pogo_consumer(IOService *service, uint16_t usage)
{
    const uint8_t report[] = {3, uint8_t(usage & 0xff), uint8_t((usage >> 8) & 0xff)};
    return pogoSubmit(service, report, sizeof(report));
}

extern "C" void opd2404_pogo_set_serial(IOService *service, const char *serial)
{
    if (!service || !serial || !serial[0]) return;
    service->setProperty("SerialNumber", serial);
    if (auto *tp = static_cast<PadPogoKeyboard *>(service)->trackpadDevice())
        tp->setProperty("SerialNumber", serial);
}

static void pogoSetChildBattery(IORegistryEntry *parent, unsigned depth, uint32_t level, uint32_t flags)
{
    if (!parent || !depth) return;
    OSIterator *it = parent->getChildIterator(gIOServicePlane);
    if (!it) return;
    while (OSObject *child = it->getNextObject()) {
        auto *entry = OSDynamicCast(IORegistryEntry, child);
        if (!entry) continue;
        if (entry->metaCast("IOHIDEventService")) {
            entry->setProperty("BatteryPercent", level, 32);
            entry->setProperty("BatteryStatusFlags", flags, 32);
            entry->setProperty("Accessory Category", "Keyboard");
        }
        pogoSetChildBattery(entry, depth - 1, level, flags);
    }
    it->release();
}

extern "C" void opd2404_pogo_battery(IOService *service, uint8_t level, uint8_t chargeState,
                                     uint8_t rawState, int chargeCurrentMa)
{
    if (!service) return;
    const uint8_t clamped = level > 100 ? 100 : level;
    const uint32_t flags = (chargeState ? 1u : 0u) | (chargeCurrentMa > 0 ? 2u : 0u);
    service->setProperty("BatteryPercent", uint32_t(clamped), 32);
    service->setProperty("BatteryStatusFlags", flags, 32);
    service->setProperty("HasBattery", true);
    service->setProperty("Accessory Category", "Keyboard");
    if (OSDictionary *info = OSDictionary::withCapacity(4)) {
        auto setNum = [&](const char *k, uint32_t v) {
            if (OSNumber *n = OSNumber::withNumber(v, 32)) {
                info->setObject(k, n);
                n->release();
            }
        };
        setNum("Level", clamped);
        setNum("ChargeState", chargeState);
        setNum("RawState", rawState);
        if (chargeCurrentMa >= 0) setNum("ChargeCurrentMa", uint32_t(chargeCurrentMa));
        service->setProperty("CaihongCoverBattery", info);
        info->release();
    }
    pogoSetChildBattery(service, 4, clamped, flags);
    if (!static_cast<PadPogoKeyboard *>(service)->isWireless()) {
        const uint8_t report[] = {4, clamped};
        pogoSubmit(service, report, sizeof(report));
    }
}


extern "C" uint64_t cai_hid_metric(unsigned index) {
    if(index>=32 && index<36) return edge::native_touch_edge_stats[index-32];
    return index<32?__atomic_load_n(&caiHid[index/4][index%4],__ATOMIC_RELAXED):0;
}

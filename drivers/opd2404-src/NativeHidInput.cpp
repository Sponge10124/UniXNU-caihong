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
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSIterator.h>
#include <pexpert/pexpert.h>
#if defined(CAIHONG_HID_22G100)
#include <IOKit/IOCatalogue.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/c++/OSNumber.h>
extern "C" bool opd2404_gop_asleep();
#if OPD_RUNTIME_014
extern "C" uint32_t opd2404_gop_wake_gen();
#endif
extern "C" bool opd_event_driver_ready();
static constexpr char kPanelProduct[] = "OPD2404 NT36532 touch and buttons";
// The factory 22G100 catalogue contains no SPI touchscreen personality.
// Register this built-in interface before it appears, leaving other HID
// devices and the original driver intact. Report 2 carries the physical keys.
static bool registerPanelInput() {
    const bool panelDriver=opd_event_driver_ready();
    auto *match = OSDictionary::withCapacity(12);
    auto *props = OSDictionary::withCapacity(2);
    auto *array = OSArray::withCapacity(1);
    auto *page = OSNumber::withNumber(0x0dULL, 32);
    auto *usage = OSNumber::withNumber(4ULL, 32);
    auto *score = OSNumber::withNumber(2000ULL, 32);
    auto field = [](OSDictionary *table, const char *key, const char *value) {
        OSString *s = OSString::withCString(value);
        bool ok = s && table->setObject(key, s);
        OSSafeReleaseNULL(s);
        return ok;
    };
    bool ok = match && props && array && page && usage && gIOCatalogue &&
        field(props, "Product", kPanelProduct) && props->setObject("Built-In", kOSBooleanTrue) &&
        match->setObject("IOPropertyMatch", props) &&
        field(match, "IOProviderClass", "IOHIDInterface") &&
        field(match, "IOClass", panelDriver ? "OPDTouchDriver" : "IOHIDEventDriver") &&
        (panelDriver ? (score && match->setObject("IOProbeScore",score)) :
            field(match, "CFBundleIdentifier", "com.apple.iokit.IOHIDFamily")) &&
        field(match, "Transport", "SPI") &&
        match->setObject("PrimaryUsagePage", page) && match->setObject("PrimaryUsage", usage) &&
        match->setObject("Built-In", kOSBooleanTrue) &&
        match->setObject("DisplayIntegrated", kOSBooleanTrue) &&
        match->setObject("DigitizerCollectionDispatch", kOSBooleanTrue) &&
        match->setObject("HIDDefaultBehavior", kOSBooleanTrue) &&
        array->setObject(match) && gIOCatalogue->addDrivers(array, false);
    OSSafeReleaseNULL(score);
    OSSafeReleaseNULL(page);
    OSSafeReleaseNULL(usage);
    OSSafeReleaseNULL(props);
    OSSafeReleaseNULL(match);
    OSSafeReleaseNULL(array);
    return ok;
}

// The 22G100 HID Sensor personality only matches 0xff0c/3. Our four
// independent sensor collections use the standard sensor page. Install
// narrow matches before IOHIDDevice publishes the interfaces, otherwise
// motionTick waits for an event driver that never attaches.
static constexpr struct {
    const char *product;
    unsigned usage;
} kBoardSensors[] = {
    {"Accelerometer", 0x73}, {"Device orientation", 0x8a},
    {"Gyro", 0x7a}, {"Compass", 0x8b}
};
static bool registerBoardSensors() {
    auto *array = OSArray::withCapacity(4);
    auto *page = OSNumber::withNumber(0x20ULL,32);
    bool ok = array && page && gIOCatalogue;
    auto field = [](OSDictionary *table,const char *key,const char *value) {
        OSString *s=OSString::withCString(value);
        bool set=s && table->setObject(key,s);
        OSSafeReleaseNULL(s);
        return set;
    };
    for (const auto &sensor : kBoardSensors) {
        if (!ok) break;
        auto *match = OSDictionary::withCapacity(9);
        auto *props = OSDictionary::withCapacity(2);
        auto *usage = OSNumber::withNumber(sensor.usage,32);
        ok = match && props && usage &&
            field(props,"Product",sensor.product) &&
            props->setObject("Built-In",kOSBooleanTrue) &&
            match->setObject("IOPropertyMatch",props) &&
            field(match,"IOProviderClass","IOHIDInterface") &&
            field(match,"IOClass","IOHIDEventDriver") &&
            field(match,"CFBundleIdentifier","com.apple.iokit.IOHIDFamily") &&
            field(match,"Transport","SPU") &&
            match->setObject("PrimaryUsagePage",page) &&
            match->setObject("PrimaryUsage",usage) &&
            match->setObject("HIDDefaultBehavior",kOSBooleanTrue) &&
            match->setObject("Built-In",kOSBooleanTrue) && array->setObject(match);
        OSSafeReleaseNULL(usage);
        OSSafeReleaseNULL(props);
        OSSafeReleaseNULL(match);
    }
    if (ok) ok=gIOCatalogue->addDrivers(array,false);
    OSSafeReleaseNULL(page);
    OSSafeReleaseNULL(array);
    return ok;
}
#endif
#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#endif
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
extern "C" void native_hid_input_observed(unsigned,int);
extern "C" void native_hid_live_checkpoint(IOService *);
extern "C" bool native_hid_input_requested(void);
extern "C" void native_touch_set_sink(void (*)(void *), void *) __attribute__((weak_import));
// Optional hardware buttons fed by the board button driver: a mask of report 2 bits, sent on every change.
#if defined(OPD_KEYS_009)
extern "C" void native_buttons_set_sink(int (*)(void *, uint32_t), void *) __attribute__((weak_import));
#if OPD_RUNTIME_016
extern "C" void opd_buttons_watch_016();
#endif
#else
extern "C" void native_buttons_set_sink(void (*)(void *, uint32_t), void *) __attribute__((weak_import));
#endif
// Optional touch digitizer fed by the board touch probe (kits/sheng/TouchProbe.cpp): finger set published with a seqlock.
extern "C" {
extern uint32_t cai_touch_metrics[14];
uint32_t cai_panel_turn=0;
#if OPD_RUNTIME_027
uint32_t opd2404_upright027=0;
#endif
#if OPD_RUNTIME_020
extern uint32_t opd2404_direct_latches;
#endif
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
    FINGER_XY_DESC 0xc0,
#if defined(CAIHONG_HID_22G100)
// Portrait X=177 mm, Y=250 mm. SI centimetres with exponent -2 give
// 0.1 mm per physical unit. Scope these globals to the two axes.
#define FINGER_XY_DESC \
    0xa4,0x05,0x01,0x55,0x0e,0x65,0x11,0x35,0x00, \
    0x09,0x30,0x15,0x00,0x26,0xff,0x7f,0x46,0xea,0x06,0x75,0x10,0x95,0x01,0x81,0x02, \
    0x09,0x31,0x46,0xc4,0x09,0x81,0x02,0xb4,
#else
#define FINGER_XY_DESC \
    0x05,0x01,0x09,0x30,0x15,0x00,0x26,0xff,0x7f,0x75,0x10,0x95,0x01,0x81,0x02, 0x09,0x31,0x81,0x02, 0x05,0x0d,
#endif
static const unsigned char touchDescriptor[]={
    0x05,0x0d,0x09,0x04,0xa1,0x01,0x85,0x03,
    FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC
    FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC FINGER_DESC
    0x09,0x54,0x75,0x08,0x95,0x01,0x15,0x00,0x26,0xff,0x00,0x81,0x02,0xc0
};
#define TOUCH_FINGERS 10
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
#if defined(CAIHONG_HID_22G100)
// OPDTouchDriver owns edge handling on 22G100.
extern "C" {volatile uint32_t native_touch_hid_multi[3];}
#elif defined(NATIVE_HID_SOURCE_API) && NATIVE_HID_SOURCE_API && !__has_feature(ptrauth_calls)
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
#if OPD_RUNTIME_014
#include "OpdOrientation.h"
#if OPD_RUNTIME_019
#include "OpdPose019.h"
static OpdPoseSource019 opdPoseSource019;
static OpdPoseCounters019 opdPoseCounts019;
#endif
#if OPD_RUNTIME_015
#include "OpdMotionStatus015.h"
#endif
#endif
namespace CaiMotion {
inline int16_t scale(int32_t raw,bool gyro){
    // SEE supplies thousandths of m/s² and rad/s. HID expects gravity in mg and gyro in mrad/s.
    int64_t v=gyro?raw:-(int64_t(raw)*100000/980665);
    return int16_t(v>32767?32767:v< -32768?-32768:v);
}
inline uint64_t pack(const int32_t *v,bool gyro,uint32_t sequence) {
    uint64_t w=uint64_t(sequence)<<48;
    for(unsigned i=0;i<3;++i)w|=uint64_t(uint16_t(scale(v[i],gyro)))<<(16*i);
    return w;
}
inline unsigned orientation(uint64_t sample) {
    const int x=int16_t(sample),y=int16_t(sample>>16),z=int16_t(sample>>32);
    const int ax=x<0?-x:x,ay=y<0?-y:y,az=z<0?-z:z;
    const int64_t mag=int64_t(x)*x+int64_t(y)*y+int64_t(z)*z;
    if(mag<750*750 || mag>1250*1250)return 0;
    if(ax>700 && ax>ay+300 && ax>az+300)return x<0?3:4;
    if(ay>700 && ay>ax+300 && ay>az+300)return y<0?1:2;
    if(az>850 && az>ax+300 && az>ay+300)return z<0?5:6;
    return 0;
}
struct Stable {
    unsigned last=0;
    unsigned next(uint64_t sample) {
        const unsigned value=orientation(sample);
        const bool stable=value==last;
        last=value;
        return stable?value:0;
    }
};
}
static const unsigned char accelDescriptor[]={
    0x05,0x20,0x09,0x73,0xa1,0x01,0x85,0x04,
#if OPD_RUNTIME_014
    // IOHIDDevice builds each interface's DeviceUsagePairs from its
    // application and physical collections before the first motionTick.
    // Advertise the same alias as stampMotion at initial matching time.
    // Restore the sensor page before declaring the unchanged X/Y/Z fields.
    0x06,0x00,0xff,0x09,0x03,0xa1,0x00,0x05,0x20,
#endif
    0x0a,0x53,0x04,0x0a,0x54,0x04,0x0a,0x55,0x04,
    0x16,0x00,0x80,0x26,0xff,0x7f,0x36,0x00,0x80,0x46,0xff,0x7f,0x55,0x0d,
    0x75,0x10,0x95,0x03,0x81,0x02,
#if OPD_RUNTIME_014
    0xc0,
#endif
    0xc0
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
// Gyro (report 6): Data Field Angular Velocity about X/Y/Z (0x457-0x459) in the Gyrometer collection (0x20/0x7a, which the same
// personality matches), int16 in mrad/s with unit exponent -3, so handleGyroReport gives rad/s. locationd's orientation detector
// (CLOrientationNotifier::startDetection) gives up with "No gyro; not detecting orientation!" on a model that has one, as the j120 does.
static const unsigned char gyroDescriptor[]={
    0x05,0x20,0x09,0x7a,0xa1,0x01,0x85,0x06,
#if OPD_RUNTIME_014
    0x06,0x00,0xff,0x09,0x09,0xa1,0x00,0x05,0x20,
#endif
    0x0a,0x57,0x04,0x0a,0x58,0x04,0x0a,0x59,0x04,
    0x16,0x00,0x80,0x26,0xff,0x7f,0x36,0x00,0x80,0x46,0xff,0x7f,0x55,0x0d,
    0x75,0x10,0x95,0x03,0x81,0x02,
#if OPD_RUNTIME_014
    0xc0,
#endif
    0xc0
};

// Compass / Magnetometer (report 7): Data Field Magnetic Flux X/Y/Z (0x485-0x487) in Compass 3D
// (0x20/0x8b), int32 in m-uT with unit exponent -3 -> uT (avoids int16 32.7 uT saturation).
static const unsigned char magDescriptor[]={
    0x05,0x20,0x09,0x8b,0xa1,0x01,0x85,0x07,
    0x0a,0x85,0x04,0x0a,0x86,0x04,0x0a,0x87,0x04,
    0x17,0x00,0x00,0x00,0x80,0x27,0xff,0xff,0xff,0x7f,
    0x37,0x00,0x00,0x00,0x80,0x47,0xff,0xff,0xff,0x7f,0x55,0x0d,
    0x75,0x20,0x95,0x03,0x81,0x02,0xc0
};
static uint64_t caiSamples[2];
static int32_t caiMag[3];
static uint32_t caiMagSeq;
static volatile uint32_t caiHid[4][4];
#if OPD_RUNTIME_014
static volatile uint32_t opdPose[4];
#if OPD_RUNTIME_015
static uint32_t opdMotionInitial[4], opdMotionSettled[4];
#endif
#endif
extern "C" void cai_motion_sample(unsigned sensor,const int32_t *xyz,uint32_t seq){
    if(sensor<2) {
        const auto axes=CaiMotion::pack(xyz,sensor==1,seq);
#if OPD_RUNTIME_019
        if(sensor==0) {
            const auto generation=opd2404_gop_wake_gen();
            opdPoseSource019.publish({axes,mach_absolute_time(),generation,opd2404_gop_asleep()});
        }
#endif
        __atomic_store_n(&caiSamples[sensor],axes,__ATOMIC_RELEASE);
    }
    else if(sensor==2){
        for(unsigned i=0;i<3;++i)__atomic_store_n(&caiMag[i],xyz[i],__ATOMIC_RELAXED);
        __atomic_store_n(&caiMagSeq,seq,__ATOMIC_RELEASE);
    }
}
extern "C" void cai_motion_log(){
#if OPD_RUNTIME_019
    auto read=[](const uint32_t &n){return __atomic_load_n(&n,__ATOMIC_RELAXED);};
    const auto &counts=opdPoseCounts019;
#if OPD_RUNTIME_020
    IOLog("cai-start20: panel=%u portrait=%u latches=%u\n",read(counts.panel),
          read(cai_panel_turn),read(opd2404_direct_latches));
#endif
#if OPD_RUNTIME_023
    IOLog("cai-pose23: flat_bridge=%u\n", read(counts.flatBridge));
#endif
#if OPD_RUNTIME_038
#if OPD_RUNTIME_041
    IOLog("cai-ax41: hold=%u refresh=%u\n",read(counts.startupHold),read(counts.startupRefresh));
#endif
    IOLog("cai-pose38: flat_wake_armed=%u sent=%u\n", read(counts.flatWakeArmed), read(counts.flatWakeSent));
#endif
    IOLog("cai-pose19: upright=%u flat=%u resume=%u stale=%u asleep=%u failed=%u\n",
          read(counts.upright),read(counts.flat),read(counts.resumed),
          read(counts.stale),read(counts.sleeping),read(counts.failed));
#endif
#if OPD_RUNTIME_015
    IOLog("cai-motion-reg: first=%u/%u/%u/%u settled=%u/%u/%u/%u\n",
          __atomic_load_n(&opdMotionInitial[0],__ATOMIC_RELAXED),
          __atomic_load_n(&opdMotionInitial[1],__ATOMIC_RELAXED),
          __atomic_load_n(&opdMotionInitial[2],__ATOMIC_RELAXED),
          __atomic_load_n(&opdMotionInitial[3],__ATOMIC_RELAXED),
          __atomic_load_n(&opdMotionSettled[0],__ATOMIC_RELAXED),
          __atomic_load_n(&opdMotionSettled[1],__ATOMIC_RELAXED),
          __atomic_load_n(&opdMotionSettled[2],__ATOMIC_RELAXED),
          __atomic_load_n(&opdMotionSettled[3],__ATOMIC_RELAXED));
#endif
#if OPD_RUNTIME_014
    IOLog("cai-pose: raw=%u seeded=%u changes=%u rearm=%u\n",
          opdPose[0],opdPose[1],opdPose[2],opdPose[3]);
#endif
    const uint64_t a=__atomic_load_n(&caiSamples[0],__ATOMIC_ACQUIRE);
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
    if(motion>4 || !dst || (motion && (touchEnabled || touchOnly))) return 0;
    if(motion==1) {first=accelDescriptor;bytes=sizeof(accelDescriptor);}
    else if(motion==2) {first=orientDescriptor;bytes=sizeof(orientDescriptor);}
    else if(motion==3) {first=gyroDescriptor;bytes=sizeof(gyroDescriptor);}
    else if(motion==4) {first=magDescriptor;bytes=sizeof(magDescriptor);}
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
    uint64_t orientationSentAt=0, orientationRefresh=0;
    uint64_t previousSample=0;
#if OPD_RUNTIME_019
    OpdPose019 pose;
#elif OPD_RUNTIME_014
    OpdOrientation stable;
#else
    CaiMotion::Stable stable;
#endif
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
        IORegistryEntry *targets[2]={driver,driver->getParentEntry(gIOServicePlane)};
        for(IORegistryEntry *t:targets) {
            if(!t)continue;
            t->setProperty("Built-In",kOSBooleanTrue);
            t->setProperty("PrimaryUsagePage",(unsigned long long)0xff00,32);
            t->setProperty("PrimaryUsage",(unsigned long long)appleUsage,32);
            t->setProperty("ReportInterval",(unsigned long long)(sensorUsage==0x8b?50000:20000),32);
            if(pairs)t->setProperty("DeviceUsagePairs",pairs);
        }
        OSSafeReleaseNULL(pairs);
        stats[0]=(stats[0]&~0xffu)|2;   // 2: event driver found and stamped
    }

#if OPD_RUNTIME_015
    unsigned motionProbeTicks=0;
#endif
#if OPD_RUNTIME_019
    void poseTick019() {
        OpdPoseSample019 sample{};
        if(!opdPoseSource019.read(sample))return;
        auto *c=caiHid[1];
        const auto previous=pose.delivered;
        const auto gen=opd2404_gop_wake_gen();
        const bool off=opd2404_gop_asleep();
#if OPD_RUNTIME_020
        pose.panelPortrait=__atomic_load_n(&cai_panel_turn,__ATOMIC_ACQUIRE)!=0;
        pose.latched=__atomic_load_n(&opd2404_direct_latches,__ATOMIC_RELAXED);
#endif
        pose.consume(sample,mach_absolute_time(),orientationRefresh,off,gen,opdPoseCounts019,
            [this,c,gen](unsigned char *bytes,size_t size){
                auto *b=IOBufferMemoryDescriptor::withBytes(bytes,size,kIODirectionNone);
                if (opd2404_gop_asleep() || opd2404_gop_wake_gen()!=gen) {
                    OSSafeReleaseNULL(b);
                    return false;
                }
                const auto rc=b?submitReport(b):kIOReturnNoMemory;
                OSSafeReleaseNULL(b);
                if(rc!=kIOReturnSuccess){c[2]=c[2]+1;return false;}
                if(bytes[1])c[1]=c[1]+1;
                else opdPose[3]=opdPose[3]+1;
                return true;
            });
        opdPose[0]=pose.stable.candidate;
        if(previous!=pose.delivered)opdPose[2]=opdPose[2]+1;
#if OPD_RUNTIME_027
        // Report successful, measured orientation changes to the scheduler.
        // Face-up boot hints, repeated refreshes and failed reports do not count.
        if (previous != pose.delivered && pose.delivered >= 1 && pose.delivered <= 4 &&
            pose.stable.candidate == pose.delivered && pose.stable.last == pose.delivered)
            __atomic_store_n(&opd2404_upright027, pose.delivered, __ATOMIC_RELAXED);
#endif
        c[3]=pose.delivered;
    }
#endif
    void motionTick(){
        if(!hasEventDriverCached())return;
#if OPD_RUNTIME_015
        if(motion>=1 && motion<=4 && motionProbeTicks<64 && ++motionProbeTicks==64) {
            IORegistryEntry *driver=eventDriver(this,4);
            __atomic_store_n(&opdMotionSettled[motion-1],opdMotionStatus015(driver,motion),__ATOMIC_RELAXED);
        }
#endif
#if OPD_RUNTIME_019
        if (motion==2) {poseTick019();return;}
#endif
        unsigned char report[13]={static_cast<unsigned char>(motion+3)};
        size_t len=7;
        if(motion==4){
            const uint32_t seq=__atomic_load_n(&caiMagSeq,__ATOMIC_ACQUIRE);
            if(!seq || seq==previousSample)return;
            previousSample=seq;
            for(unsigned i=0;i<3;++i){
                const uint32_t u=static_cast<uint32_t>(__atomic_load_n(&caiMag[i],__ATOMIC_RELAXED));
                for(unsigned j=0;j<4;++j)report[1+i*4+j]=static_cast<unsigned char>(u>>(8*j));
            }
            len=13;
        }else{
            auto value=__atomic_load_n(&caiSamples[motion==3?1:0],__ATOMIC_ACQUIRE);
            if(value==previousSample)return;
            previousSample=value;
#if !OPD_RUNTIME_019
            if(motion==2){
#if OPD_RUNTIME_014
                unsigned code=stable.next(value,mach_absolute_time(),orientationRefresh,
                                          opd2404_gop_asleep(),opd2404_gop_wake_gen());
                opdPose[0]=stable.candidate;
#else
                unsigned code=stable.next(value);
#endif
                if(!code)return;
                // A service that attaches after boot (or after a backboardd
                // restart) missed the first stable report. Re-announce only
                // on a fresh physical sample, never replay an old timestamp.
                const uint64_t now=mach_absolute_time();
#if OPD_RUNTIME_014
                const bool resume=stable.resumeEdge();
                if(!resume && code==previousOrientation && now-orientationSentAt<orientationRefresh)return;
                // Re-assert a stable boot orientation for late subscribers.
                // Clear the edge first, without raising the ambiguous bit.
                if(code==previousOrientation && code<=4 && !stable.asleep && orientationRefresh &&
                   (resume || (now-stable.first)/orientationRefresh<90)) {
                    for(unsigned i=0;i<8;++i)report[2+i]=static_cast<unsigned char>(now>>(8*i));
                    auto *clear=IOBufferMemoryDescriptor::withBytes(report,10,kIODirectionNone);
                    const auto result=clear?submitReport(clear):kIOReturnNoMemory;
                    OSSafeReleaseNULL(clear);
                    if(result!=kIOReturnSuccess){caiHid[1][2]=caiHid[1][2]+1;return;}
                    opdPose[3]=opdPose[3]+1;
                }
                const uint64_t stamp=mach_absolute_time();
#else
                if(code==previousOrientation && now-orientationSentAt<orientationRefresh)return;
                const uint64_t stamp=now;
#endif
                report[1]=static_cast<unsigned char>(1u<<code);
                for(unsigned i=0;i<8;++i)report[2+i]=static_cast<unsigned char>(stamp>>(8*i));
                len=10;
            }else
#endif
            for(unsigned i=0;i<6;++i)report[1+i]=static_cast<unsigned char>(value>>(8*i));
        }
        auto *b=IOBufferMemoryDescriptor::withBytes(report,len,kIODirectionNone);
        auto rc=b?submitReport(b):kIOReturnNoMemory;
        OSSafeReleaseNULL(b);
        auto *c=caiHid[motion-1];
        if(rc==kIOReturnSuccess){
            c[1]=c[1]+1;
#if !OPD_RUNTIME_019
#if OPD_RUNTIME_014
            if(motion==2){
                stable.sent();
                if(stable.bootstrap)opdPose[1]=opdPose[1]+1;
                if(previousOrientation!=stable.last)opdPose[2]=opdPose[2]+1;
            }
#endif
            if(motion==2){previousOrientation=stable.last;c[3]=stable.last;orientationSentAt=mach_absolute_time();}
#endif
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
    // Fingers sent as down in the previous report; a vanished identifier gets one explicit tip-up report.
    int prevIds[TOUCH_FINGERS]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
    int prevX[TOUCH_FINGERS]={},prevY[TOUCH_FINGERS]={};
#if defined(CAIHONG_HID_22G100)
    // Bits refer to slots in the last accepted report, not hardware IDs.
    unsigned pendingLiftSlots=0;
#endif
    unsigned prevTurns=0;
    uint64_t heldReportDeadline=0;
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
#if defined(CAIHONG_HID_22G100)
        // An ID can be recycled before its previous tip-up has reached HID.
        // Send that lift at its old coordinates first. Other contacts retain
        // their current positions, even if the producer reordered the slots.
        if(self->pendingLiftSlots && count) {
            int keptIds[TOUCH_FINGERS],keptX[TOUCH_FINGERS],keptY[TOUCH_FINGERS];
            unsigned kept=0;
            for(unsigned i=0;i<count;++i) {
                bool reused=false;
                for(unsigned j=0;j<TOUCH_FINGERS && !reused;++j)
                    reused=(self->pendingLiftSlots & (1u<<j)) && (ids[i]&0xff)==(self->prevIds[j]&0xff);
                if(reused) continue;
                keptIds[kept]=ids[i];keptX[kept]=xs[i];keptY[kept]=ys[i];
                ++kept;
            }
            if(kept<count) {
                self->sendTouchSet(kept,keptIds,keptX,keptY);
                if(self->pendingLiftSlots) return; // one failed attempt per sample
            }
        }
        self->sendTouchSet(count,ids,xs,ys);
    }
    void sendTouchSet(unsigned count,const int *ids,const int *xs,const int *ys) {
        NativeHidInput *self=this;
#endif
        // Sizes follow the axis maxima of the touch core: 30480 long, 20320 short, mapped to the same 0..32767 range.
        unsigned char report[1+TOUCH_FINGERS*6+1]={3};
        unsigned slot=0;
        int nextIds[TOUCH_FINGERS],nextX[TOUCH_FINGERS],nextY[TOUCH_FINGERS];
        // v519: DPU caiFacing() is unconditionally logical (0 flip) across Portrait & Landscape,
        // so finger touch unconditionally matches physical (sy, 2119-sx) alongside Apple Pencil.
        (void)__atomic_load_n(&cai_panel_turn,__ATOMIC_ACQUIRE);
        unsigned nextTurns=0;
        for(unsigned i=0;i<count && slot<TOUCH_FINGERS;++i,++slot) {
            nextTurns|=1u<<slot;
            unsigned x=32767u-transformCoordinate(ys[i],20320);
            unsigned y=transformCoordinate(xs[i],30480);
            unsigned char *f=report+1+slot*6;
            f[0]=3;f[1]=(unsigned char)(ids[i]&0xff);f[2]=(unsigned char)x;f[3]=(unsigned char)(x>>8);f[4]=(unsigned char)y;f[5]=(unsigned char)(y>>8);   // tip, valid
            nextIds[slot]=ids[i];nextX[slot]=(int)x;nextY[slot]=(int)y;
        }
        const unsigned downCount=slot;
        // Do not turn a stationary contact into a 240 Hz stream of drag updates.
        // Never suppress a lift, identity change, movement or failed delivery.
        if(downCount && mach_absolute_time()<self->heldReportDeadline) {
            unsigned k=0;
            while(k<downCount && self->prevIds[k]==nextIds[k] &&
                  self->prevX[k]==nextX[k] && self->prevY[k]==nextY[k]) ++k;
            if(k==downCount && (k==TOUCH_FINGERS || self->prevIds[k]<0)) return;
        }
        self->heldReportDeadline=0;
        if(downCount>=2)edge::native_touch_hid_multi[0]=edge::native_touch_hid_multi[0]+1;
        if(downCount>edge::native_touch_hid_multi[1])edge::native_touch_hid_multi[1]=downCount;
        // Identifiers that were down and are gone: tip up at the last known position. They are matched by identifier, not by slot:
        // the producer packs its fingers, so when one lifts the others move down a slot and a slot match would lift a finger still
        // down and leave the lifted one stuck.
        for(unsigned j=0;j<TOUCH_FINGERS;++j) {
            const int id=self->prevIds[j];
            if(id<0)continue;
            bool kept=false;
            for(unsigned i=0;i<downCount && !kept;++i)kept=(ids[i]&0xff)==(id&0xff);
            if(kept || slot>=TOUCH_FINGERS)continue;
#if defined(CAIHONG_HID_22G100)
            self->pendingLiftSlots|=1u<<j;
#endif
            unsigned char *f=report+1+slot*6;
            f[0]=2;f[1]=(unsigned char)(id&0xff);   // tip up, valid
            f[2]=(unsigned char)self->prevX[j];f[3]=(unsigned char)(self->prevX[j]>>8);
            f[4]=(unsigned char)self->prevY[j];f[5]=(unsigned char)(self->prevY[j]>>8);
            ++slot;edge::native_touch_hid_multi[2]=edge::native_touch_hid_multi[2]+1;
        }
        if(!slot)return;
        report[1+TOUCH_FINGERS*6]=(unsigned char)slot;
        IOBufferMemoryDescriptor *buffer=IOBufferMemoryDescriptor::withBytes(report,sizeof(report),kIODirectionNone);
        IOReturn result=buffer?self->submitReport(buffer):kIOReturnNoMemory;
        OSSafeReleaseNULL(buffer);
        native_hid_input_observed(6,result);
        __atomic_fetch_add(&cai_touch_metrics[result?10:9],1u,__ATOMIC_RELAXED);
        __atomic_store_n(&cai_touch_metrics[11],uint32_t(result),__ATOMIC_RELAXED);
        const unsigned retry=__atomic_load_n(&cai_touch_metrics[12],__ATOMIC_RELAXED);
        if (result && !downCount && retry<3) {
            __atomic_store_n(&cai_touch_metrics[12],retry+1,__ATOMIC_RELEASE);
            __atomic_fetch_add(&cai_touch_metrics[13],1u,__ATOMIC_RELAXED);
        } else {
            __atomic_store_n(&cai_touch_metrics[12],0u,__ATOMIC_RELEASE);
        }
        if (!result) {
#if defined(CAIHONG_HID_22G100)
            self->pendingLiftSlots=0;
#endif
            if(downCount) clock_interval_to_deadline(100,kMillisecondScale,&self->heldReportDeadline);
            for(unsigned j=0;j<TOUCH_FINGERS;++j) {
                self->prevIds[j]=j<downCount?nextIds[j]:-1;
                if(!j) self->prevTurns=nextTurns;
                if(j<downCount){self->prevX[j]=nextX[j];self->prevY[j]=nextY[j];}
            }
        }
        native_touch_hid_reports=native_touch_hid_reports+1;
    }
    // The button driver's thread calls buttonsNotify on every change of the pressed set.
#if defined(OPD_KEYS_009)
    static int buttonsNotify(void *context,uint32_t mask) {
        auto *self=static_cast<NativeHidInput *>(context);
        if (!self || !self->inputLoop) return kIOReturnNotReady;
        return self->inputLoop->runAction(&NativeHidInput::buttonsAction,self,reinterpret_cast<void *>(uintptr_t(mask)));
    }
#else
    static void buttonsNotify(void *context,uint32_t mask) {
        NativeHidInput *self=static_cast<NativeHidInput *>(context);
        if(self && self->inputLoop)self->inputLoop->runAction(&NativeHidInput::buttonsAction,self,reinterpret_cast<void *>(uintptr_t(mask)));
    }
#endif
    static IOReturn buttonsAction(OSObject *owner,void *mask,void *,void *,void *) {
#if defined(OPD_KEYS_009)
        auto *self=OSDynamicCast(NativeHidInput,owner);
        if (!self || !self->hasEventDriverCached()) return kIOReturnNotReady;
#else
        NativeHidInput *self=OSDynamicCast(NativeHidInput,owner);if(!self)return kIOReturnSuccess;
#endif
#if defined(CAIHONG_HID_22G100)
        // Only a debounced physical power press requests activity. Keep
        // normal HID press and release delivery, including while asleep.
        if ((uintptr_t(mask) & 2u) && !(self->buttons & 2u) && opd2404_gop_asleep()) {
            if (auto *root = IOService::getPMRootDomain())
                root->requestUserActive(self, "OPD2404PowerKey");
        }
#endif
        self->buttons=static_cast<uint8_t>(uintptr_t(mask)&0xe);
        if(!self->hasEventDriverCached())return kIOReturnSuccess;
        unsigned char report[]={2,static_cast<unsigned char>((self->down?1:0)|self->buttons)};
        IOBufferMemoryDescriptor *buffer=IOBufferMemoryDescriptor::withBytes(report,sizeof(report),kIODirectionNone);
        IOReturn result=buffer?self->submitReport(buffer):kIOReturnNoMemory;
        OSSafeReleaseNULL(buffer);
        native_hid_input_observed(4,result);
#if defined(OPD_KEYS_009)
        return result;
#else
        return kIOReturnSuccess;
#endif
    }
    bool hasEventDriverCached() {
        if(!eventDriverFound) {
            IORegistryEntry *driver=eventDriver(this,4);
            eventDriverFound=driver!=nullptr;
            if(driver) IOLog("cai-input: profile=%u motion=%u screen=%u buttons=%u matched=1\n",
                unsigned(!caiLegacyHid),motion,unsigned(touchOnly||touchEnabled),unsigned(!motion&&!touchOnly));
#if OPD_RUNTIME_015
            if(driver && motion>=1 && motion<=4)
                __atomic_store_n(&opdMotionInitial[motion-1],opdMotionStatus015(driver,motion),__ATOMIC_RELAXED);
#endif
            if(driver && motion==1)stampMotion(driver,3,0x73,caiHid[0]);
            if(driver && motion==2)stampBuiltIn(driver,caiHid[1],true);
            if(driver && motion==3)stampMotion(driver,9,0x7a,caiHid[2]);
            if(driver && motion==4)stampMotion(driver,6,0x8b,caiHid[3]);
#if !defined(CAIHONG_HID_22G100)
            if(driver && (touchEnabled || touchOnly))edge::install(driver);
#endif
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
        if(self->motion){self->motionTick();source->setTimeoutMS(16);return;}
        native_hid_live_checkpoint(self);
        if(self->touchOnly){source->setTimeoutMS(1000);return;}
#if OPD_RUNTIME_016 && defined(OPD_KEYS_009)
        if(!self->down)opd_buttons_watch_016();
#endif
        if(!self->down && !hasEventDriver(self,4)) {
            native_hid_input_observed(3,0);
            source->setTimeoutMS(1000);
            return;
        }
        native_hid_input_observed(3,1);
        if(!self->down && !native_hid_input_requested()) {source->setTimeoutMS(1000);return;}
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
    void setTouchOnly() {touchOnly=true;}
    IOWorkLoop *getWorkLoop() const override {return inputLoop;}
    OSString *newTransportString() const override {return OSString::withCString(motion?"SPU":(touchOnly || (!caiLegacyHid && touchEnabled))?"SPI":"Virtual");}
    OSString *newProductString() const override {
#if defined(CAIHONG_HID_22G100)
        if (motion && motion<=4) return OSString::withCString(kBoardSensors[motion-1].product);
        if (touchEnabled && !motion && !touchOnly && !caiLegacyHid) return OSString::withCString(kPanelProduct);
#endif
        return OSString::withCString(motion==1?"Accelerometer":motion==2?"Device orientation":motion==3?"Gyro":motion==4?"Compass":touchOnly?"Offline touch digitizer":"Offline HID input probe");
    }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if(!out)return kIOReturnBadArgument;
        if(!caiLegacyHid) {
            unsigned char profile[sizeof(touchDescriptor)+sizeof(caiButtonsDescriptor)];
            const size_t n=caiHidProfile(motion,touchOnly,touchEnabled,profile,sizeof(profile));
            if(!n) return kIOReturnBadArgument;
            *out=IOBufferMemoryDescriptor::withBytes(profile,n,kIODirectionNone);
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
        if(motion){
            setProperty("Built-In",true);
            setProperty("ReportInterval",static_cast<unsigned long long>(motion==4?50000:20000),32);
            setProperty("LocationID",static_cast<unsigned long long>(0x02000050u+motion),32);
            if(motion==2)nanoseconds_to_absolutetime(1000000000ULL,&orientationRefresh);
        }
        touchEnabled=!motion && PE_parse_boot_argn("touch-hid",&touch,sizeof(touch)) && touch==1;
#if defined(CAIHONG_HID_22G100)
        // IOHIDDevice and IOHIDEventService otherwise advertise 8 ms. Give
        // the event system the active poll period in microseconds before it
        // snapshots the provider, without throttling reports or retiming them.
        if ((touchOnly || touchEnabled) && !motion && !caiLegacyHid) {
            unsigned point=0, polling=1, us=4167;
            PE_parse_boot_argn("touch-point",&point,sizeof(point));
            PE_parse_boot_argn("touch-poll",&polling,sizeof(polling));
            PE_parse_boot_argn("cai-poll-us",&us,sizeof(us));
            if (us && (us<4000 || us>6000)) us=4167;
            if (point==1 && polling && us)
                setProperty("ReportInterval",static_cast<unsigned long long>(us),32);
        }
#endif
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
#if defined(CAIHONG_HID_22G100)
            // 22G100 backboardd rejects an internal digitizer with a displayUUID.
            // The panel still has its own IOMFBUUID.
            const bool linked=false;
#else
            char text[37];caiPanelIdentity(text);
            const bool linked=!getProperty("displayUUID") && setProperty("displayUUID",text);
#endif
            // Keep IOHID's complete DeviceUsagePairs, including the button collection.
            const bool page=setProperty("DeviceUsagePage",(unsigned long long)0x0d,32);
            const bool usage=setProperty("DeviceUsage",(unsigned long long)4,32);
            IOLog("cai-link: device=1 linked=%u usage=%u\n",unsigned(linked),unsigned(page&&usage));
        }
#endif
#if defined(CAIHONG_HID_22G100)
        if(touchEnabled && !motion && !touchOnly && !caiLegacyHid)
            IOLog("cai-input: panel match registered=%u\n",unsigned(registerPanelInput()));
#endif
        if(!IOHIDDevice::start(provider))return false;
        IOLog("cai-input: profile=%u motion=%u screen=%u buttons=%u ready=1\n",
              unsigned(!caiLegacyHid),motion,unsigned(touchOnly||touchEnabled),unsigned(!motion&&!touchOnly));
        timer=IOTimerEventSource::timerEventSource(this,tick);
        if(!timer || inputLoop->addEventSource(timer)!=kIOReturnSuccess) {
            OSSafeReleaseNULL(timer);IOHIDDevice::stop(provider);return false;
        }
        if(touchOnly||touchEnabled) {
            if(&native_touch_set_sink)native_touch_set_sink(&NativeHidInput::touchNotify,this);
        }
        if(!motion && !touchOnly && &native_buttons_set_sink){
#if !defined(CAIHONG_HID_22G100)
            caiVolumeStart(provider);
#endif
            native_buttons_set_sink(&NativeHidInput::buttonsNotify,this);
        }
        setProperty("OfflineInputProbe",true);
        native_hid_input_observed(2,0);
        timer->setTimeoutMS(motion ? 16 : 1000);return true;
    }
    void stop(IOService *provider) override {
        if((touchOnly||touchEnabled) && &native_touch_set_sink)native_touch_set_sink(nullptr,nullptr);
        if(!motion && !touchOnly && &native_buttons_set_sink)native_buttons_set_sink(nullptr,nullptr);
        if(timer){timer->cancelTimeout();inputLoop->removeEventSource(timer);OSSafeReleaseNULL(timer);}
        IOHIDDevice::stop(provider);
    }
    void free() override {OSSafeReleaseNULL(inputLoop);IOHIDDevice::free();}
};
OSDefineMetaClassAndStructors(NativeHidInput,IOHIDDevice)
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
#if defined(CAIHONG_HID_22G100)
    unsigned legacy=0;
    if (!PE_parse_boot_argn("cai-kbd-compat",&legacy,sizeof(legacy)) || legacy!=1) {
        const bool registered=registerBoardSensors();
        IOLog("cai-motion: catalogue=%u\n",unsigned(registered));
    }
#endif
    for(unsigned i=0;i<4;++i){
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


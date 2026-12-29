// SPDX-License-Identifier: BSD-2-Clause-Patent
// OPD2404 integrated panel, iPadOS 18.6.2 (22G100). The standard HID
// collection driver owns contact tracking, calibration and button delivery.
#include <IOKit/hid/IOHIDEventDriver.h>
#include <IOKit/hid/IOHIDEvent.h>
#include <IOKit/IOLib.h>
#if defined(CAIHONG_HID_22G100)
#include "OPDTouchRouteMonitor.h"
#endif

static_assert(sizeof(IOHIDEventDriver) == 0x108 && sizeof(IOHIDEvent) == 0x50,
              "22G100 IOHIDFamily headers required");

extern "C" {
// Started, down, move, up, edge starts, confirmed edge starts, cancels, errors.
volatile uint32_t opd_gesture_stats[8];
}

class OPDTouchDriver : public IOHIDEventDriver {
    OSDeclareDefaultStructors(OPDTouchDriver)
    // Match the OPD2404 24A446 edge policy through 22G100's own IOHID
    // accessors. The contact index is an unsigned byte, not the array slot.
    bool fromEdge[256] = {};
#if defined(CAIHONG_HID_22G100)
    opdroute::Monitor route;
#endif
    static bool nearEdge(IOFixed x, IOFixed y) {
        // 24A446's normalized thresholds, independent of display rotation.
        constexpr int one = 1 << 16;
        constexpr int edgeX = 48 * one / 3048, edgeY = 48 * one / 2032;
        return x < edgeX || x > one - edgeX || y < edgeY || y > one - edgeY;
    }
    static void count(unsigned field) {
        __atomic_fetch_add(&opd_gesture_stats[field], 1u, __ATOMIC_RELAXED);
    }
    struct Contacts {
        IOHIDEvent *changed = nullptr;
        bool multiple = false, edge = false, startedAtEdge = false;
    };
    static uint32_t maskOf(IOHIDEvent *event) {
        return uint32_t(event->getIntegerValue(kIOHIDEventFieldDigitizerEventMask));
    }
    static void tag(IOHIDEvent *event, uint32_t mask) {
        if (!(mask & kIOHIDDigitizerEventFromEdgeTip))
            event->setIntegerValue(kIOHIDEventFieldDigitizerEventMask,
                                   mask | kIOHIDDigitizerEventFromEdgeTip);
    }
    void annotate(IOHIDEvent *child, Contacts &contacts) {
        if (child->getType() != kIOHIDEventTypeDigitizer) return;
        const uint32_t index = child->getIntegerValue(kIOHIDEventFieldDigitizerIndex);
        if (index >= sizeof(fromEdge) / sizeof(fromEdge[0])) { count(7); return; }
        const uint32_t mask = maskOf(child);
        const bool touch = child->getIntegerValue(kIOHIDEventFieldDigitizerTouch) != 0;
        const bool change = mask & kIOHIDDigitizerEventTouch;
        const bool cancel = mask & kIOHIDDigitizerEventCancel;
        if (change && touch) {
            fromEdge[index] = nearEdge(child->getFixedValue(kIOHIDEventFieldDigitizerX),
                                       child->getFixedValue(kIOHIDEventFieldDigitizerY));
            count(1);
            if (fromEdge[index]) { count(4); contacts.startedAtEdge = true; }
        } else if (change) count(3);
        else if (touch && (mask & kIOHIDDigitizerEventPosition) && !cancel) count(2);
        if (cancel) count(6);
        if (fromEdge[index]) {
            contacts.edge = true;
            tag(child, mask);
            if (change && touch) {
                if (maskOf(child) == (mask | kIOHIDDigitizerEventFromEdgeTip)) count(5);
                else count(7);
            }
        }
        // Keep the edge bit on the final event. A new down on a recycled
        // index gets its own decision. Never drop or fabricate a transition.
        if ((!touch && change) || cancel) fromEdge[index] = false;
        if (change || cancel || (mask & kIOHIDDigitizerEventPosition)) {
            if (contacts.changed) contacts.multiple = true;
            contacts.changed = child;
        }
    }
    bool handleStart(IOService *provider) override {
        if (!IOHIDEventDriver::handleStart(provider)) return false;
        memset(fromEdge, 0, sizeof(fromEdge));
#if defined(CAIHONG_HID_22G100)
        route.start();
#endif
        // A single collection and finger occupy ~240 bytes. Give this panel's
        // user client room for a burst during an expensive compositor frame.
        setProperty("QueueSize", 65536ULL, 32);
        __atomic_store_n(&opd_gesture_stats[0], 1u, __ATOMIC_RELAXED);
        IOLog("cai-input: OPDTouchDriver ready\n");
        return true;
    }
    void dispatchEvent(IOHIDEvent *event, IOOptionBits options) override {
#if defined(CAIHONG_HID_22G100)
        bool sampled = false;
#endif
        if (event && event->getType() == kIOHIDEventTypeDigitizer) {
            OSArray *children = event->getChildren();
            Contacts contacts;
            if (children && children->getCount()) {
                for (unsigned i = 0; i < children->getCount(); ++i) {
                    OSObject *child = children->getObject(i);
                    if (child && child->metaCast("IOHIDEvent"))
                        annotate(static_cast<IOHIDEvent *>(child), contacts);
                }
                // Preserve the collection's own flags, centroid, identity,
                // pressure, child mask and all other native fields.
                if (contacts.edge) {
                    const uint32_t mask = maskOf(event);
                    tag(event, mask);
                    if (contacts.startedAtEdge && maskOf(event) !=
                        (mask | kIOHIDDigitizerEventFromEdgeTip)) count(7);
                }
#if defined(CAIHONG_HID_22G100)
                sampled = route.begin(this, event, contacts.changed, contacts.multiple);
#endif
            } else if (!children && !event->getIntegerValue(kIOHIDEventFieldDigitizerCollection)) {
                annotate(event, contacts);
#if defined(CAIHONG_HID_22G100)
                sampled = route.begin(this, event, event, false);
#endif
            } else if (maskOf(event) & kIOHIDDigitizerEventCancel) {
                // A collection-wide cancel can arrive with no children.
                memset(fromEdge, 0, sizeof(fromEdge));
                count(6);
#if defined(CAIHONG_HID_22G100)
                sampled = route.begin(this, event, nullptr, false);
#endif
            }
        }
        IOHIDEventDriver::dispatchEvent(event, options);
#if defined(CAIHONG_HID_22G100)
        if (sampled) route.finish(true);
#endif
    }
};
OSDefineMetaClassAndStructors(OPDTouchDriver, IOHIDEventDriver)

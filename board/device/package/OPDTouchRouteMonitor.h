// SPDX-License-Identifier: BSD-2-Clause-Patent
// Diagnostic boot only. Observe the existing user client, never open a second
// service, change a notification port, or read from the shared event queue.
#pragma once
#include <libkern/c++/OSSerialize.h>
#include <libkern/c++/OSString.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include "OPDTouchRoute.h"
#include "OPDTouchSequence.h"

extern "C" {
extern volatile uint32_t opd_touch_raw_stats[8];
extern volatile uint32_t opd_touch_draw_stats[8];
extern volatile uint32_t opd_touch_selection_stats[8];
extern unsigned int kdebug_enable;
}

namespace opdroute {
enum Field { Who, Stage, Position, Move, Sample, In, Read, Drop, Miss, Uncertain, Total, Notify,
             ParentFlags, ChildFlags, Fields };
static uint32_t published[Fields], sequence;
static uint64_t visibleUntil;
static uint32_t lastRaw;
// One boot-lifetime buffer, shared with asynchronous HID and UIKit trace
// callbacks. Allocate once on service start, never on the input or draw path.
static opdseq::Journal *bootJournal;
static uint64_t ticksPerMs;
inline opdseq::Journal *sequenceLog() {
    return __atomic_load_n(&bootJournal,__ATOMIC_ACQUIRE);
}
inline bool routeEnabled() {
    static uint32_t mode;
    unsigned cached = __atomic_load_n(&mode, __ATOMIC_ACQUIRE);
    if (!cached) {
        unsigned arg = 0;
        cached = PE_parse_boot_argn("hid-route", &arg, sizeof(arg)) && arg == 1 ? 1 : 2;
        __atomic_store_n(&mode, cached, __ATOMIC_RELEASE);
    }
    return cached == 1;
}

class Monitor {
    bool enabled = false;
    unsigned busy = 0;
    uint64_t interval = 0, next = 0, lifetime = 0;
    uint32_t position = 0, move = 0, stage = 0;
    // One previous location for the current contact only. No locations leave this object.
    IOFixed x = 0, y = 0;
    uint32_t path = UINT32_MAX, parentFlags = 0, childFlags = 0;
    Track track;
    Queue pre;
    IORegistryEntry *selected = nullptr;
    OSSerialize *serializer = nullptr;

    bool snapshot(IORegistryEntry *entry, Queue &q) {
        OSObject *debug = entry->copyProperty("DebugState");
        if (!debug) return false;
        stage = 3;
        serializer->clearText();
        const bool ok = debug->serialize(serializer) && serializer->getLength() <= 4096 &&
                        q.parse(serializer->text());
        debug->release();
        return ok;
    }
    static Owner identify(IORegistryEntry *entry) {
        OSObject *obj = entry->copyProperty("IOUserClientCreator");
        OSString *s = OSDynamicCast(OSString, obj);
        Owner value = creator(s ? s->getCStringNoCopy() : nullptr);
        OSSafeReleaseNULL(obj);
        return value;
    }
    void select(IORegistryEntry *service) {
        stage = 0;
        serializer = OSSerialize::withCapacity(4096);
        if (!serializer) return;
        OSIterator *it = service->getChildIterator(gIOServicePlane);
        if (!it) return;
        stage = 1;
        Owner best = None;
        while (OSObject *obj = it->getNextObject()) {
            auto *entry = OSDynamicCast(IORegistryEntry, obj);
            if (!entry || !entry->metaCast("IOHIDEventServiceUserClient")) continue;
            stage = 2;
            Queue q;
            if (!entry->getRegistryEntryID() || !snapshot(entry, q)) continue;
            const Owner who = identify(entry);
            if (selected && (who < best || (who == best && q.attempts <= pre.attempts))) continue;
            entry->retain();
            OSSafeReleaseNULL(selected);
            selected = entry;
            best = who;
            pre = q;
        }
        it->release();
        if (selected) {
            stage = 4;
            track.observe(selected->getRegistryEntryID(), best, pre);
        }
    }
    void publish() {
        const uint32_t values[Fields] = {track.owner, stage, position, move, track.sampled,
            track.enqueued, track.read, track.lost, track.missed, track.ambiguous,
            uint32_t(track.drops), uint32_t(track.notify), parentFlags, childFlags};
        __atomic_fetch_add(&sequence, 1u, __ATOMIC_ACQ_REL);
        for (unsigned i = 0; i < Fields; ++i)
            __atomic_store_n(&published[i], values[i], __ATOMIC_RELAXED);
        __atomic_store_n(&visibleUntil, mach_absolute_time() + lifetime, __ATOMIC_RELAXED);
        __atomic_fetch_add(&sequence, 1u, __ATOMIC_RELEASE);
    }
public:
    void start() {
        enabled = routeEnabled();
        nanoseconds_to_absolutetime(100000000, &interval);
        nanoseconds_to_absolutetime(25000000000ULL, &lifetime);
        if (enabled && !sequenceLog()) {
            __atomic_store_n(&ticksPerMs,interval/100,__ATOMIC_RELAXED);
            opdseq::Journal *expected=nullptr;
            auto *storage=static_cast<opdseq::Journal *>(IOMallocZero(sizeof(opdseq::Journal)));
            if (storage && !__atomic_compare_exchange_n(&bootJournal,&expected,storage,
                        false,__ATOMIC_RELEASE,__ATOMIC_RELAXED)) IOFree(storage,sizeof(*storage));
        }
    }
    bool begin(IORegistryEntry *service, IOHIDEvent *hand, IOHIDEvent *finger, bool multiple) {
        if (!enabled || __atomic_exchange_n(&busy, 1u, __ATOMIC_ACQUIRE)) return false;
        uint32_t mask = hand->getIntegerValue(kIOHIDEventFieldDigitizerEventMask);
        bool moving = false;
        const uint32_t tip = finger ? uint32_t(finger->getIntegerValue(kIOHIDEventFieldDigitizerEventMask)) : 0;
        const bool boundary = (mask | tip) & (kIOHIDDigitizerEventTouch | kIOHIDDigitizerEventCancel);
        // Read both timestamp representations. User space requests the original
        // for HID signposts and the absolute value for UIEventFetcher.
        auto *record=sequenceLog();
        if (record && (finger || (mask & kIOHIDDigitizerEventCancel))) {
            IOHIDEvent *f=finger?finger:hand;
            const opdseq::Observation o{
                hand->getTimeStamp(), hand->getTimeStampOfType(kIOHIDEventTimestampTypeDefault),
                f->getTimeStamp(), uint32_t(f->getIntegerValue(kIOHIDEventFieldDigitizerIndex)),
                uint32_t(f->getIntegerValue(kIOHIDEventFieldDigitizerIdentity)), mask, tip,
                f->getFixedValue(kIOHIDEventFieldDigitizerX), f->getFixedValue(kIOHIDEventFieldDigitizerY),
                f->getIntegerValue(kIOHIDEventFieldDigitizerTouch)!=0,
                f->getIntegerValue(kIOHIDEventFieldDigitizerRange)!=0,
                f->getIntegerValue(kIOHIDEventFieldDigitizerType)==kIOHIDDigitizerTransducerTypeFinger,
                f->getIntegerValue(kIOHIDEventFieldDigitizerDidUpdateMask)!=0, multiple
            };
            const uint64_t at=mach_absolute_time();
            if (record->acquire()) { record->add(o,at); record->release(); }
        }
        if (!multiple && finger && hand->getIntegerValue(kIOHIDEventFieldDigitizerTouch) &&
            finger->getIntegerValue(kIOHIDEventFieldDigitizerTouch) &&
            !((mask | tip) & kIOHIDDigitizerEventCancel)) {
            uint32_t id = finger->getIntegerValue(kIOHIDEventFieldDigitizerIndex);
            IOFixed fx = finger->getFixedValue(kIOHIDEventFieldDigitizerX);
            IOFixed fy = finger->getFixedValue(kIOHIDEventFieldDigitizerY);
            // Native collections may carry FromEdgeTip on both parent and
            // child. Test the phase bits, ignoring edge and attribute flags.
            if ((tip & kIOHIDDigitizerEventPosition) && !boundary) {
                ++position;
                moving = path == id && id <= 255 && (fx != x || fy != y);
                if (moving) ++move;
            }
            path = id; x = fx; y = fy;
        } else if (boundary || multiple) {
            path = UINT32_MAX;
            x = y = 0;
        }
        const uint64_t now = mach_absolute_time();
        // Warm up on down, check for a drained ring on up, and bracket only
        // verified moves. Leave the original dispatch call outside all locks.
        if (!boundary && (!moving || now < next)) {
            __atomic_store_n(&busy, 0u, __ATOMIC_RELEASE);
            return false;
        }
        if (moving) {
            parentFlags = mask;
            childFlags = tip;
            next = now + interval;
        }
        select(service);
        if (!moving || !selected) {
            finish(false);
            return false;
        }
        return true;
    }
    void finish(bool paired) {
        if (paired && selected) {
            Queue post;
            if (snapshot(selected, post)) {
                track.pair(pre, post);
                stage = 5;
            }
        }
        OSSafeReleaseNULL(selected);
        OSSafeReleaseNULL(serializer);
        publish();
        __atomic_store_n(&busy, 0u, __ATOMIC_RELEASE);
    }
};
} // namespace opdroute

extern "C" void opd_touch_signpost(unsigned spring, uint32_t code, uint64_t a1, uint64_t a2,
                                   uint64_t a3, uint64_t a4) {
    using namespace opdroute;
    auto *record=sequenceLog();
    if (!record) return;
    opdseq::trace(*record,spring!=0,code,a1,a2,a3,a4,mach_absolute_time(),
                  120*__atomic_load_n(&ticksPerMs,__ATOMIC_RELAXED));
}

extern "C" int opd_touch_dispatch_summary(char *path, char *flow, char *dispatch, unsigned capacity) {
    using namespace opdroute;
    using namespace opdseq;
    auto *record=sequenceLog();
    if (!record) return 0;
    uint64_t ms=__atomic_load_n(&ticksPerMs,__ATOMIC_RELAXED);
    Summary r{};
    unsigned mix,breaks,missed,unknown;
    if (!ms || !record->acquire()) return 0;
    record->snapshot(r,mix,breaks,missed,unknown);
    record->release();
    int n=snprintf(path,capacity,
        "PATH%u E%u M%u U%u TAG%u PX%u MS%u GAP%u ERR%u/%u/%u/%u BR%u/%u/%u MIX%u CX%u H%x/%x",
        r.serial,r.edge,r.moves,r.up,r.tagged,r.px,unsigned(r.span/ms),unsigned(r.gap/ms),
        r.clock,r.unexpected,r.mismatch,r.wrong,breaks,missed,unknown,mix,r.cancelled,
        r.firstMask,r.lastMask);
    int f=snprintf(flow,capacity,
        "FLOW K%u S%u V%u F%u SYS%u B%u Q%u SB%u UI%u DU%u/%u/%u LAG%u G%u/%u/%u/%u DL%u UPD%u SK%u BUSY%u",
        __atomic_load_n(&kdebug_enable,__ATOMIC_RELAXED),r.passed[Service],r.passed[Session],r.passed[SessionEnd],r.passed[System],
        r.passed[Direct],r.passed[Connection],r.passed[Client],r.passed[UIKit],
        r.bounds[Service],r.bounds[System],r.bounds[UIKit],unsigned(r.late/ms),
        r.allow,r.deny,r.revoke,r.gesture,r.link,r.didUpdate,r.skipped,__atomic_load_n(&record->contention,__ATOMIC_RELAXED));
    int d=snprintf(dispatch,capacity,
        "DISP IN%u OUT%u RDY%u FL%x APP%u WIN%u R%u DU%u/%u/%u MS%u ALL%u/%u CLK%u CS%u/%u/%u/%u",
        r.passed[QueueBegin],r.passed[QueueEnd],r.shouldSend,r.flags,r.passed[AppTouch],r.withWindow,
        r.rounded,r.bounds[QueueBegin],r.bounds[QueueEnd],r.bounds[AppTouch],unsigned(r.queueLag/ms),
        r.queueCalls,r.appCalls,r.timing,r.transition,r.ticks,r.progress,r.changes);
    return n>0 && n<=150 && unsigned(n)<capacity && f>0 && f<=150 && unsigned(f)<capacity &&
           d>0 && d<=150 && unsigned(d)<capacity;
}

// The panel and boot log both get a consistent copy, without sharing any
// IORegistry objects or doing allocations on the display path.
extern "C" int opd_route_line(char *out, unsigned capacity, int live) {
    using namespace opdroute;
    if (!routeEnabled()) return 0;
    const uint32_t start = __atomic_load_n(&sequence, __ATOMIC_ACQUIRE);
    if (start & 1) return 0;
    // If a raw swipe never reaches a digitizer collection, the panel must
    // still report the earlier counters. No new source of touch events.
    uint32_t raw[3];
    for (unsigned i = 0; i < 3; ++i)
        raw[i] = __atomic_load_n(&opd_touch_raw_stats[i], __ATOMIC_RELAXED);
    const uint32_t total = raw[0] + raw[1] + raw[2];
    if (!start && !total) return 0;
    if (live && total && total != __atomic_load_n(&lastRaw, __ATOMIC_RELAXED)) {
        __atomic_store_n(&lastRaw, total, __ATOMIC_RELAXED);
        uint64_t ttl;
        nanoseconds_to_absolutetime(25000000000ULL, &ttl);
        __atomic_store_n(&visibleUntil, mach_absolute_time() + ttl, __ATOMIC_RELAXED);
    }
    if (live && mach_absolute_time() >= __atomic_load_n(&visibleUntil, __ATOMIC_RELAXED)) return 0;
    uint32_t v[Fields];
    for (unsigned i = 0; i < Fields; ++i) v[i] = __atomic_load_n(&published[i], __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (start != __atomic_load_n(&sequence, __ATOMIC_RELAXED)) return 0;
    const char *owner = v[Who] == BB ? "BB" : v[Who] == HID ? "HID" :
        v[Who] == Other ? "OTHER" : v[Who] == Unknown ? "UNK" : "NONE";
    return snprintf(out, capacity, "%s P%u MOVE%u S%u IN%u READ%u DROP%u MISS%u X%u T%u N%u Q%u RAW%u/%u/%u MS%u F%u H%x/%x MT%u/%u VB%u/%u",
        owner, v[Position], v[Move], v[Sample], v[In], v[Read], v[Drop], v[Miss],
        v[Uncertain], v[Total], v[Notify], v[Stage], raw[0], raw[1], raw[2],
        __atomic_load_n(&opd_touch_draw_stats[1], __ATOMIC_RELAXED),
        __atomic_load_n(&opd_touch_draw_stats[4], __ATOMIC_RELAXED), v[ParentFlags], v[ChildFlags],
        __atomic_load_n(&opd_touch_selection_stats[1],__ATOMIC_RELAXED),
        __atomic_load_n(&opd_touch_selection_stats[4],__ATOMIC_RELAXED),
        __atomic_load_n(&opd_touch_draw_stats[6],__ATOMIC_RELAXED),
        __atomic_load_n(&opd_touch_draw_stats[7],__ATOMIC_RELAXED));
}

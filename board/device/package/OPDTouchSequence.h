// SPDX-License-Identifier: BSD-2-Clause-Patent
// Correlate existing 22G100 IOKit/UIKit signposts with native digitizer
// timestamps. No event pointers, positions, user buffers or payloads in the ring.
#pragma once
#include <stdint.h>

namespace opdseq {
// IDs verified against this device's 22G100 IOKit and UIKitCore. SessionEnd
// means the filter call returned. Only System implies it produced an event.
enum Hop : unsigned {
    Service, Session, SessionEnd, System, Direct, Connection, Client, UIKit,
    QueueBegin, QueueEnd, AppTouch, HopCount
};
enum Phase : unsigned { Down = 1, Motion = 2, Lift = 4 };
struct Observation {
    uint64_t absolute, original, child;
    uint32_t id, identity, mask, tip;
    int32_t x, y;
    bool touching, range, finger, update, multiple;
};
struct Summary {
    uint64_t last, gap, late, span;
    unsigned serial, down, moves, up, edge, tagged, mismatch, cancelled, skipped;
    unsigned clock, split, wrong, didUpdate, unexpected, uiflags, px;
    unsigned passed[HopCount], bounds[HopCount];
    unsigned allow, deny, revoke, gesture, link, firstMask, lastMask;
    uint64_t queueLag, previousProgress;
    unsigned shouldSend, flags, withWindow, rounded;
    unsigned queueCalls, appCalls, timing, transition, ticks, progress, changes;
};
struct Stamp {
    uint64_t absolute, original;
    unsigned serial, phase, seen;
};
struct Journal {
    // Access only under the short non-waiting gate below. Two summaries allow
    // callbacks for a completed swipe to arrive after the next tap starts.
    static constexpr unsigned Size = 256;
    Stamp recent[Size];
    Summary current, best;
    uint64_t start, lastMarker;
    int32_t x0, y0, x, y;
    unsigned serial, cursor, available, id, identity, interrupted, multi, orphan, invalid, marker;
    unsigned active, busy, contention;
    bool acquire() {
        if (!__atomic_exchange_n(&busy,1u,__ATOMIC_ACQUIRE)) return true;
        __atomic_fetch_add(&contention,1u,__ATOMIC_RELAXED);
        return false;
    }
    void release() { __atomic_store_n(&busy,0u,__ATOMIC_RELEASE); }
    static bool prefer(const Summary &a, const Summary &b) {
        if (!a.serial) return false;
        if (!b.serial) return true;
        // A drag outranks a short tap. Among actual drags prefer edge starts.
        if ((a.px>=40)!=(b.px>=40)) return a.px>=40;
        if (a.px>=40 && a.edge!=b.edge) return a.edge!=0;
        if (a.px!=b.px) return a.px>b.px;
        return a.moves>=b.moves;
    }
    void close(bool broken) {
        if (!active) return;
        if (broken) { ++interrupted; ++current.split; }
        if (prefer(current,best)) best=current;
        active=0; current={}; x0=y0=x=y=0; id=identity=0; start=0;
    }
    static unsigned pixels(int32_t a, int32_t b, unsigned scale) {
        int64_t delta=int64_t(a)-b;
        return unsigned((uint64_t(delta<0?-delta:delta)*scale+32768)>>16);
    }
    void add(const Observation &o, uint64_t now) {
        const bool cancel=(o.mask|o.tip)&0x80;
        if (cancel) { if (active) ++current.cancelled; close(true); return; }
        if (o.multiple) { ++multi; close(true); return; }
        if (o.id>=30) { ++invalid; close(true); return; }
        const bool change=o.tip&2u;
        if (change && o.touching) {
            close(true);
            current={}; current.serial=++serial; current.down=1;
            current.edge=(o.tip&0x800u)!=0;
            current.firstMask=o.tip;
            active=1; id=o.id; identity=o.identity; start=o.absolute;
            x=x0=o.x; y=y0=o.y;
        } else if (!active || o.id!=id) {
            if (o.touching || change) ++orphan;
            close(true); return;
        }
        Summary &r=current;
        if (identity!=o.identity) ++r.mismatch;
        if (!o.finger || (o.touching && !o.range)) ++r.wrong;
        if (o.update) ++r.didUpdate;
        if (!o.absolute || !o.original || o.absolute<=r.last || o.absolute>now) ++r.clock;
        if (o.child!=o.absolute) ++r.unexpected;
        if (r.last && o.absolute>r.last && o.absolute-r.last>r.gap) r.gap=o.absolute-r.last;
        if (o.absolute>=start) r.span=o.absolute-start;
        r.last=o.absolute;
        unsigned phase=0;
        if (change) {
            if (!o.touching) ++r.up;
            phase=o.touching?Down:Lift;
        } else if (o.touching && (x!=o.x || y!=o.y)) {
            if (!(o.tip&4)) { ++r.skipped; }
            else {
                phase=Motion;
                ++r.moves;
                if ((o.tip&o.mask&0x800u)!=0) ++r.tagged;
                r.lastMask=o.tip;
            }
            unsigned dx=pixels(o.x,x0,2120),dy=pixels(o.y,y0,3000);
            if (dx>r.px) r.px=dx;
            if (dy>r.px) r.px=dy;
            x=o.x; y=o.y;
        }
        if (phase && o.absolute && o.original) {
            recent[cursor++%Size]={o.absolute,o.original,r.serial,phase,0};
            if (available<Size) ++available;
        }
        if (!o.touching) close(!change);
    }
    void hit(Hop h,uint64_t stamp,uint64_t now,uint64_t detail=0) {
        if (!stamp) return;
        const bool absTime=h==Direct || h>=UIKit;
        for (unsigned i=0;i<available;++i) {
            Stamp &v=recent[(cursor-1-i)%Size];
            // UIApplication converts the timestamp via double media seconds.
            // Only allow a one-tick round trip inside an open digitizer
            // dispatch. Never associate an unrelated send by wall time.
            if (h==AppTouch) {
                if (!(v.seen&(1u<<QueueBegin)) || (v.seen&(1u<<QueueEnd))) continue;
                const auto delta=v.absolute>stamp?v.absolute-stamp:stamp-v.absolute;
                if (delta>1) continue;
            } else if ((absTime?v.absolute:v.original)!=stamp) continue;
            if (v.seen&(1u<<h)) return;
            v.seen|=1u<<h;
            Summary *r=v.serial==current.serial?&current:v.serial==best.serial?&best:nullptr;
            if (!r) return;
            if (v.phase==Motion) ++r->passed[h];
            else r->bounds[h]|=v.phase;
            if (h==UIKit) {
                lastMarker=now; marker=r->serial;
                if (now>=v.absolute && now-v.absolute>r->late) r->late=now-v.absolute;
                if (now<v.absolute) ++r->uiflags;
            } else if (h==QueueBegin) {
                if (now>=v.absolute && now-v.absolute>r->queueLag) r->queueLag=now-v.absolute;
            } else if (h==QueueEnd && v.phase==Motion) {
                // Low bit indicates nonstationary touches on the normal path.
                // Other exits may pass 0, and eligibility does not imply sendEvent:.
                if (detail&1) ++r->shouldSend;
                r->flags|=unsigned(detail)&0x1e;
            } else if (h==AppTouch && v.phase==Motion) {
                if ((detail>>16)&0x3ff) ++r->withWindow;
                if (stamp!=v.absolute) ++r->rounded;
            }
            return;
        }
    }
    // These counts cover a short window, including coalesced/re-timed
    // dispatches and other SpringBoard work. They do not prove causality.
    void context(uint32_t code,uint64_t value,uint64_t now,uint64_t window) {
        if (!marker || now<lastMarker || now-lastMarker>window) return;
        if (active && current.serial!=marker) return;
        Summary *r=current.serial==marker?&current:best.serial==marker?&best:nullptr;
        if (!r) return;
        switch (code) {
        case 0x2b8700f4: ++r->queueCalls; break;
        case 0x2b8701ac: ++r->appCalls; break;
        case 0x2b87010c: ++r->link; break;
        case 0x2b870180: ++r->gesture; break;
        case 0x2b8701a8:
            if (value&1) ++r->allow; else ++r->deny;
            if (value&2) ++r->revoke;
            break;
        case 0x2b8701e0: ++r->timing; break;
        case 0x2b840344: ++r->transition; break;
        case 0x2b840340: ++r->ticks; break;
        case 0x2b840350:
            if (r->progress++ && r->previousProgress!=value) ++r->changes;
            r->previousProgress=value;
            break;
        }
    }
    void snapshot(Summary &r,unsigned &mix,unsigned &breaks,unsigned &missed,unsigned &unknown) {
        r=prefer(current,best)?current:best;
        mix=multi; breaks=interrupted; missed=orphan; unknown=invalid;
    }
};
// The callback receives scalar values from kdebug_trace64 only. Ignore
// all other processes, types and markers. Match against the kernel times
// before advancing a per-stage count. No inference from queue latency.
inline void trace(Journal &log,bool spring,uint32_t code,uint64_t a1,uint64_t a2,
                  uint64_t a3,uint64_t a4,uint64_t now,uint64_t window) {
    Hop hop=HopCount;
    uint64_t stamp=a1;
    bool contextual=false;
    if (spring) {
        switch(code) {
            case 0x05238080: if (a2!=11) return; hop=Client; break;
            case 0x2b870104: if (uint32_t(a2)!=11) return; hop=UIKit; stamp=a4; break;
            case 0x2b8700f4: case 0x2b8700f8:
                if (a1!=11) return;
                hop=code==0x2b8700f4?QueueBegin:QueueEnd;
                stamp=a2; contextual=hop==QueueBegin; break;
            case 0x2b8701ac:
                if (a1&0xff) return; // UIEventTypeTouches
                hop=AppTouch; stamp=a2; contextual=true; break;
            case 0x2b8701a8: case 0x2b870180: case 0x2b87010c: case 0x2b8701e0:
            case 0x2b840344: case 0x2b840340: case 0x2b840350:
                contextual=true; break;
            default:return;
        }
    } else {
        switch(code) {
            case 0x05238100: if (a3!=11) return; hop=Service; break;
            case 0x05238144: hop=Session; break;
            case 0x0523814a: hop=SessionEnd; break;
            case 0x05238044: hop=System; break;
            case 0x2b8a0004: hop=Direct; break;
            case 0x052380c0: if (a2!=0) return; hop=Connection; break;
            default:return;
        }
    }
    if (!log.acquire()) return;
    if (contextual) log.context(code,code==0x2b840350?a1:a2,now,window);
    if (hop!=HopCount) log.hit(hop,stamp,now,hop==AppTouch?a1:a3);
    log.release();
}
} // namespace opdseq

// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "OpdOrientation.h"
#if OPD_RUNTIME_020
#include "OpdBootPose020.h"
#endif

// Report 5 is driven by the accelerometer. The SEE callback and the HID timer
// are independent: carry the acquisition time and wake generation along with
// the vector so a queued pre-wake sample cannot vote in the next generation.
struct OpdPoseSample019 {
    uint64_t axes, time;
    uint32_t generation;
    bool asleep;
};

struct OpdPoseSource019 {
    uint32_t version;
    OpdPoseSample019 latest;

    // One producer (PadSensors' SEE receive loop). Readers never block it or
    // wait for a writer; a collision just defers reading to the next tick.
    void publish(const OpdPoseSample019 &sample) {
        __atomic_fetch_add(&version, 1u, __ATOMIC_SEQ_CST);
        __atomic_store_n(&latest.axes, sample.axes, __ATOMIC_SEQ_CST);
        __atomic_store_n(&latest.time, sample.time, __ATOMIC_SEQ_CST);
        __atomic_store_n(&latest.generation, sample.generation, __ATOMIC_SEQ_CST);
        __atomic_store_n(&latest.asleep, sample.asleep, __ATOMIC_SEQ_CST);
        __atomic_fetch_add(&version, 1u, __ATOMIC_SEQ_CST);
    }
    bool read(OpdPoseSample019 &sample) const {
        const auto first = __atomic_load_n(&version, __ATOMIC_SEQ_CST);
        if (first & 1u) return false;
        sample.axes = __atomic_load_n(&latest.axes, __ATOMIC_SEQ_CST);
        sample.time = __atomic_load_n(&latest.time, __ATOMIC_SEQ_CST);
        sample.generation = __atomic_load_n(&latest.generation, __ATOMIC_SEQ_CST);
        sample.asleep = __atomic_load_n(&latest.asleep, __ATOMIC_SEQ_CST);
        return sample.time && first == __atomic_load_n(&version, __ATOMIC_SEQ_CST);
    }
};

struct OpdPoseCounters019 {
    uint32_t upright, flat, resumed, stale, sleeping, failed;
#if OPD_RUNTIME_020
    uint32_t panel;
#endif
#if OPD_RUNTIME_023
    uint32_t flatBridge;
#endif
#if OPD_RUNTIME_038
    uint32_t flatWakeArmed, flatWakeSent;
#if OPD_RUNTIME_041
    uint32_t startupHold, startupRefresh;
#endif
#endif
    static void add(uint32_t &n) { __atomic_fetch_add(&n,1u,__ATOMIC_RELAXED); }
};

struct OpdPose019 {
    OpdOrientation stable;
    uint64_t observed = 0, lastSuccess = 0;
    unsigned delivered = 0;
    bool cleared = false;
#if OPD_RUNTIME_020
    OpdBootPose020 boot;
    bool panelPortrait=false;
    uint32_t latched=0;
#endif
#if OPD_RUNTIME_023
#if OPD_RUNTIME_041
    // A cold boot can get stuck on three launch frames until registration
    // finishes. Keep the existing flat bootstrap direction valid through
    // the first UI frames. Only fresh FaceUp samples can continue the hold.
    uint64_t startupHoldAt = 0;
    unsigned startupRefreshes = 0;
    uint32_t startupLatches = 0;
#endif
    uint64_t flatBridgeStamp = 0;
    uint8_t flatBridgeWaves = 0;
    bool flatBridgeEnded = false;
#if OPD_RUNTIME_036
    // 035 held exactly three startup frames while LaunchServices seeded.
    // Allow one hint in that interval. Later hints require an active desktop.
    static constexpr unsigned waveAges[] = {15u, 65u, 85u, 100u};
#elif OPD_RUNTIME_033
    static constexpr unsigned waveAges[] = {5u, 65u, 85u, 100u};
#else
    static constexpr unsigned waveAges[] = {5u, 65u, 85u};
#endif
    static constexpr unsigned waveCount = sizeof(waveAges) / sizeof(waveAges[0]);
#endif
#if OPD_RUNTIME_038
    // Keep the first real wake separate from the upright rotation state.
    // A late subscriber can miss the single FaceUp edge before auto-lock.
    uint64_t flatWakeAt = 0;
    uint32_t sleepLatches = 0;
    bool wakeSeen = false;
#endif

    // Seven flags on page ff0c with the sample time in the ff15/2 child.
    // A zero is an edge reset, not the "ambiguous" bit.
    template<class Send>
    static bool report(unsigned code, uint64_t stamp, Send &send) {
        unsigned char bytes[10] = {5,static_cast<unsigned char>(code ? 1u<<code : 0)};
        for (unsigned i=0; i<8; ++i) bytes[2+i]=static_cast<unsigned char>(stamp>>(8*i));
        return send(bytes,sizeof(bytes));
    }

    template<class Send>
    void consume(const OpdPoseSample019 &s, uint64_t now, uint64_t second,
                 bool asleep, uint32_t generation, OpdPoseCounters019 &counts, Send send) {
        if (!second || !s.time || s.time<=observed) return;
        if (s.time>now || now-s.time>second/8 || s.generation!=generation) {
            OpdPoseCounters019::add(counts.stale);
            return;
        }
        observed=s.time;
        if (asleep || s.asleep) {
            // Do not commit an edge or advance stability during blanking.
#if OPD_RUNTIME_038
            sleepLatches = latched;
            flatWakeAt = 0;
#endif
            stable.asleep=true;
#if OPD_RUNTIME_020
            boot.ended=true;
#endif
#if OPD_RUNTIME_023
            flatBridgeEnded = true;
#endif
            OpdPoseCounters019::add(counts.sleeping);
            return;
        }
#if OPD_RUNTIME_038
        if (stable.previous && stable.generation != generation) {
            // A repeated display-on request can advance the generation
            // without a sleep. It must not consume or trigger this wake.
            flatWakeAt = 0;
            if (stable.asleep && !wakeSeen) {
                wakeSeen = true;
                if (!stable.seenUpright && stable.last == 5 && delivered == 5 && !cleared &&
                    (s.time - stable.first) / second < 150u) {
                    flatWakeAt = s.time;
                    OpdPoseCounters019::add(counts.flatWakeArmed);
                }
            }
        }
#endif
        // Compute gravity independently of the one-shot panel hint below.
        // A face-up tablet alone cannot tell portrait from landscape.
        unsigned code=stable.next(s.axes,s.time,second,false,generation,false);
#if OPD_RUNTIME_020
        if (stable.resumeEdge() || stable.resumePending) boot.ended=true;
        const bool hint=boot.usePanel(code,stable.seenUpright,s.time,stable.first,second,
                                      panelPortrait,latched);
        if (hint) code=1;
#endif
#if OPD_RUNTIME_023
        // Build 023: On 22G100, backboardd rotates portrait->3000x2120 on GPU so
        // DPU's panelPortrait stays 0 even on portrait boot, and flat-on-desk boot
        // (code=5 FaceUp) never re-emits after t=1s before LaunchServices finishes.
        // Briefly report portrait (1) during startup so late subscribers can
        // resolve HNDScreenBounds(), then return to real FaceUp (5). Stops on any
        // real upright pose, sleep, face-down, or age>=150s.
        bool bridge023 = false;
        if (!flatBridgeEnded && !hint && second && stable.first && s.time >= stable.first) {
            const uint64_t age023 = (s.time - stable.first) / second;
            if (stable.seenUpright || code == 6u || age023 >= 150u ||
                stable.resumeEdge() || stable.resumePending) {
                flatBridgeEnded = true;
            } else if (code == 5u) {
#if OPD_RUNTIME_036
                // Finish the current pulse even after advancing the index.
                const bool ready = latched >= 16u || (!flatBridgeWaves && latched >= 3u);
#else
                const bool ready = latched >= 16u;
#endif
                if (flatBridgeStamp && s.time >= flatBridgeStamp && s.time - flatBridgeStamp < second) {
                    bridge023 = true;
                } else if (ready && flatBridgeWaves < waveCount &&
                           age023 >= waveAges[flatBridgeWaves] &&
                           (!flatBridgeStamp || s.time - flatBridgeStamp >= 10u * second)) {
                    bridge023 = true;
                }
            }
        }
#if OPD_RUNTIME_041
        bool refresh041 = false;
        if (startupHoldAt) {
            const uint64_t age = (s.time-startupHoldAt)/second;
            if (flatBridgeEnded || hint || age >= 24 || code != 5 ||
                stable.candidate != 5 || stable.resumePending) {
                flatBridgeEnded = true;
                bridge023 = false;
            } else {
                bridge023 = true;
                // A new subscriber only sees an edge. Limit to two more
                // edges while there is fresh display activity, never a
                // periodic one-second clear on a stationary tablet.
                refresh041 = latched > startupLatches && startupRefreshes < 2 &&
                             age >= (startupRefreshes ? 10u : 4u);
            }
        }
#endif
        if (bridge023) code = 1u;
#endif
        if (!code) return;
        const bool upright=code<=4;
        const bool resume=stable.resumeEdge();
#if OPD_RUNTIME_038
        if (flatWakeAt && (stable.seenUpright || code != 5 || delivered != 5 ||
            (s.time - flatWakeAt) / second >= 5u || (s.time - stable.first) / second >= 150u))
            flatWakeAt = 0;
        // Use the measured flag and acquisition timestamp only. Never
        // consume the pending upright transition on this flat report.
        const bool refreshFlat = flatWakeAt && stable.last == 5 && latched >= 16u && latched > sleepLatches;
#else
        const bool refreshFlat = false;
#endif
        if (!cleared && code==delivered) {
            // The regular periodic refresh is for a real upright pose only.
            // After the usual boot window, bound retries to one every 5 s
            // through the 180 s system-app wait. A wake or gap takes priority.
            const auto elapsed=(s.time-stable.first)/second;
#if OPD_RUNTIME_041
            if (startupHoldAt && bridge023) {
                if (!refresh041) return;
            } else
#endif
            if (!resume && !refreshFlat && (!upright || elapsed>=185 ||
                (s.time-lastSuccess)/second < (elapsed<90 ? 1u : 5u))) return;
            if (s.time-lastSuccess<2 || !report(0,s.time-1,send)) {
                OpdPoseCounters019::add(counts.failed);
                return;
            }
            cleared=true;
        }
        // A failed rising edge must be retried on the next fresh sample,
        // including if the first successful clear was the only wake edge.
        if (!report(code,s.time,send)) {
            OpdPoseCounters019::add(counts.failed);
            return;
        }
        cleared=false;
        delivered=code;
#if OPD_RUNTIME_038
        if (refreshFlat) {
            flatWakeAt = 0;
            OpdPoseCounters019::add(counts.flatWakeSent);
        }
#endif
#if OPD_RUNTIME_020
        if (hint) {
            boot.stamp=s.time;
            OpdPoseCounters019::add(counts.panel);
        }
#endif
#if OPD_RUNTIME_023
        if (bridge023) {
#if OPD_RUNTIME_041
            if (!startupHoldAt && latched >= 16u && (s.time-stable.first)/second >= 60u) {
                startupHoldAt = s.time;
                startupLatches = latched;
                OpdPoseCounters019::add(counts.startupHold);
            } else if (refresh041) {
                ++startupRefreshes;
                startupLatches = latched;
                OpdPoseCounters019::add(counts.startupRefresh);
            }
#endif
            if (!flatBridgeStamp || s.time - flatBridgeStamp >= second) {
                flatBridgeStamp = s.time;
                if (flatBridgeWaves < waveCount) ++flatBridgeWaves;
            }
            OpdPoseCounters019::add(counts.flatBridge);
        }
#endif
        lastSuccess=s.time;
        stable.sent();
#if OPD_RUNTIME_023
        if (!hint && !bridge023)
#elif OPD_RUNTIME_020
        if (!hint)
#endif
            OpdPoseCounters019::add(upright ? counts.upright : counts.flat);
        if (resume) OpdPoseCounters019::add(counts.resumed);
    }
};

#pragma once
#include "OpdCadence027.h"

#if OPD_RUNTIME_041
extern "C" unsigned long long opd2404_poster_cycle041;
#endif

// On 22G100 SpringBoard schedules a replacement snapshot *after* the
// orientation animation. Observe work for up to 1.3s, not a 1.3s boost.
// Spend the existing poster budget only if a busy CPU and actual rendering
// coincide after the 400ms UI window. Never manufacture a cache read.
struct OpdPosterBurst029 {
    OpdPosterBurst027 burst;
    unsigned long long poseLeft = 0;
    enum Reason { Read, Rotation, Thermal, Unavailable, Cooldown, Reasons };
    unsigned counts[Reasons] = {};
    Reason reason = Read;
    bool report = false;
#if OPD_RUNTIME_036
    unsigned long long deferredRead = 0;
#endif
#if OPD_RUNTIME_041
    unsigned long long quietAfterTarget = 0;

    // A single switcher fetch probes several files. The old per-lookup
    // grant can last well past the final rename. Only pause that extra vote
    // after 96 ms of quiet *following* the temp cycle. Never cancel the
    // budget: work resuming at the next poll immediately gets the old vote.
    bool quietTail(unsigned reads, unsigned long long dt, bool fresh,
                   unsigned peak, bool rendering, bool alreadyBoosted) {
        constexpr unsigned long long wait = 96000000ull;
        if (fresh || !reads || !burst.remaining || rendering || alreadyBoosted ||
            peak >= 250u || !dt || dt > 32000000ull ||
            __atomic_load_n(&opd2404_poster_cycle041, __ATOMIC_RELAXED) !=
                (static_cast<unsigned long long>(reads) << 32 | 0x10000u)) {
            quietAfterTarget = 0;
            return false;
        }
        // The first sample can include time before the target was seen.
        // Use 1 as an armed sentinel, then count only full quiet intervals.
        if (!quietAfterTarget) quietAfterTarget = 1;
        else if (quietAfterTarget <= wait) quietAfterTarget += dt;
        return quietAfterTarget > wait;
    }
#endif

    void note(Reason which) {
        reason = which;
        const unsigned n = ++counts[which];
        report = n <= 2 || !(n & 127u);
    }

    bool update(unsigned reads, unsigned long long dt, bool awake, bool gaming,
                int temperatureMc, unsigned peak, bool rotated,
                bool alreadyBoosted, bool rendering) {
        report = false;
        const bool fresh = reads != burst.previous;
#if OPD_RUNTIME_035
        const bool hot = temperatureMc <= 0 || temperatureMc >= 94000;
#else
        const bool hot = temperatureMc <= 0 || temperatureMc >= 80000;
#endif
        const bool unavailable = !awake || gaming || !dt || dt > 100000000ull;
        const bool cooling = burst.cooldown != 0;
        // A brief invalid sample must not reset an active three-second
        // budget and immediately re-arm it on the next valid sample.
        if ((hot || unavailable) && burst.budget) {
            burst.budget = burst.remaining = 0;
            burst.cooldown = 3000000000ull;
        }
        const bool active = burst.update(reads, dt, awake, gaming, temperatureMc, peak);
#if OPD_RUNTIME_041
        const bool pauseTail = quietTail(reads, dt, fresh, peak,
                                         rendering || rotated || poseLeft, alreadyBoosted);
#endif
        if (fresh)
            note(hot ? Thermal : unavailable ? Unavailable : active ? Read : Cooldown);
#if OPD_RUNTIME_036
        // TSENS is sampled every 250 ms. A read rejected on a hot sample
        // may still be decoding after the next one. Remember only that
        // edge, expire it on sleep or cooldown and never change the cap.
        if (unavailable || cooling || burst.cooldown || temperatureMc <= 0 || active) {
            deferredRead = 0;
        } else if (fresh && hot) {
            deferredRead = 500000000ull;
        } else {
            deferredRead = dt < deferredRead ? deferredRead - dt : 0;
        }
        if (deferredRead && temperatureMc < 90000 && !alreadyBoosted &&
            peak >= 250u && rendering) {
            deferredRead = poseLeft = 0;
            if (!burst.budget) burst.budget = 3000000000ull;
            burst.remaining = burst.budget < 80000000ull ? burst.budget : 80000000ull;
            note(Read);
            return true;
        }
#endif
        if (hot || unavailable || cooling || burst.cooldown) {
            poseLeft = 0;
            return false;
        }
        poseLeft = rotated ? 1300000000ull : dt < poseLeft ? poseLeft - dt : 0;
#if OPD_RUNTIME_041
        if (pauseTail && active && !poseLeft) return false;
#endif
        if (active || alreadyBoosted || !poseLeft || poseLeft > 900000000ull ||
            peak < 250u || !rendering) return active;
        if (!burst.budget) burst.budget = 3000000000ull;
        unsigned long long span = poseLeft > 80000000ull ? 80000000ull : poseLeft;
        burst.remaining = span > burst.budget ? burst.budget : span;
        // A rotation buys exactly one short tail, even if the render queue
        // is still busy after it expires.
        poseLeft = 0;
        note(Rotation);
        return true;
    }
};

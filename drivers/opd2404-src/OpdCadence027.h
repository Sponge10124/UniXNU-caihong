#pragma once

// 22G100 submits a small desktop update every ~50 ms even with no input.
// A 100 ms watch renewed by every single latch never expires on that stream.
static inline bool opdWatch027(bool touch, bool transition, unsigned latches,
                               unsigned latchHz, unsigned submits) {
    return touch || transition || latches >= 2u ||
           (latches && (latchHz >= 30u || submits >= 3u));
}

// PosterBoard looks up a batch of cache keys, then synchronously loads the
// full-quality and floating layers. No display latches arrive during decode.
// Reuse existing UI caps while the CPU is working. Bound both the run and
// its duty cycle even if a client loops on the same cache miss.
struct OpdPosterBurst027 {
    unsigned previous = 0;
    unsigned long long budget = 0, remaining = 0, cooldown = 0;
    bool update(unsigned reads, unsigned long long dt, bool awake, bool gaming,
                int temperatureMc, unsigned peak) {
        const unsigned count = reads - previous;
        previous = reads;
        if (cooldown) {
            cooldown = dt < cooldown ? cooldown - dt : 0;
            return false;
        }
        if (!awake || gaming || !dt || dt > 100000000ull ||
#if OPD_RUNTIME_035
            temperatureMc <= 0 || temperatureMc >= 94000) {
#elif OPD_RUNTIME_034
            temperatureMc <= 0 || temperatureMc >= 88000) {
#else
            temperatureMc <= 0 || temperatureMc >= 80000) {
#endif
            budget = remaining = 0;
            return false;
        }
        if (budget) {
            if (dt >= budget) {
                budget = remaining = 0;
                cooldown = 3000000000ull;
                return false;
            }
            budget -= dt;
        }
        remaining = dt < remaining ? remaining - dt : 0;
        if (count) {
            if (!budget) budget = 3000000000ull;
            remaining += (count > 16u ? 16u : count) * 240000000ull;
            if (remaining > budget) remaining = budget;
        }
        return remaining && (count || peak >= 120u);
    }
};

// The governor samples more often than one frame. Fence polling alone must
// not restart the 350 ms animation hold on a quiet desktop. A full 64 ms
// window plus a further low-load interval avoids filtering short transitions.
struct OpdQuiet027 {
    unsigned long long elapsed = 0;
#if OPD_RUNTIME_032
    unsigned long long cooldown = 0;
#endif

    bool update(bool valid, unsigned long long dt, unsigned long long window,
                unsigned latches, unsigned avg, unsigned instant, bool longJob,
                bool interaction
#if OPD_RUNTIME_032
                , bool allowPulse = false, unsigned long long busy = 0
#endif
                ) {
#if OPD_RUNTIME_032
        // A 0.9 ms job in a 2 ms early wake measures 45% even at 20 Hz.
        // Preserve an already quiet run for ONE short pulse. Never count it
        // towards initial qualification or suppress a second burst in 120 ms.
        cooldown = dt < cooldown ? cooldown - dt : 0;
#if OPD_RUNTIME_033
        constexpr unsigned long long kPulseMaxDt = 6000000ull;
        constexpr unsigned long long kPulseMaxBusy = 2000000ull;
        constexpr unsigned long long kPulseCooldown = 40000000ull;
#else
        constexpr unsigned long long kPulseMaxDt = 3000000ull;
        constexpr unsigned long long kPulseMaxBusy = 1000000ull;
        constexpr unsigned long long kPulseCooldown = 120000000ull;
#endif
#if OPD_RUNTIME_034
        if (allowPulse && !cooldown && valid &&
            dt && dt <= kPulseMaxDt && busy && busy < kPulseMaxBusy && busy <= dt &&
            window >= 64000000ull && latches && latches <= 2u && avg < 4u &&
            instant >= 32u && !longJob && !interaction) {
            cooldown = kPulseCooldown;
            if (elapsed < 120000000ull) elapsed += dt;
            return elapsed >= 120000000ull;
        }
#else
        if (allowPulse && elapsed >= 120000000ull && !cooldown && valid &&
            dt && dt <= kPulseMaxDt && busy && busy < kPulseMaxBusy && busy <= dt &&
            window >= 64000000ull && latches && latches <= 2u && avg < 4u &&
            instant >= 32u && !longJob && !interaction) {
            cooldown = kPulseCooldown;
            return true;
        }
#endif
#endif
        if (!valid || !dt || dt > 32000000ull || window < 64000000ull ||
            latches > 2u || avg >= 6u || instant >= 32u || longJob || interaction) {
            elapsed = 0;
            return false;
        }
        if (elapsed < 120000000ull) elapsed += dt;
        return elapsed >= 120000000ull;
    }
};

#if OPD_RUNTIME_028
// Coalesce only periodic timeouts. A pending submit or fence notification
// must still terminate the same interruptible wait. Never extend the blind
// sleep used at the ceiling, when sensors are invalid or during a transition.
static inline unsigned opdGpuPoll028(bool asleep, bool active, bool extended,
                                    bool wakeable, bool quiet, unsigned level,
                                    bool contact, bool pending) {
    if (asleep) return 400;
    if (active) return 6;
    if (!extended) return 32;
    return wakeable && quiet && level == 1 && !contact && !pending ? 20 : 12;
}

struct OpdHangNotice028 {
    unsigned last = 0;
    bool observe(unsigned n) {
        // The ring snapshot is rewritten with a zero sentinel.
        if (!n || n == last) return false;
        last = n;
        return n <= 4u || !(n & (n-1u));
    }
};
#endif

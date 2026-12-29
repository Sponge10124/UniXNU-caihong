// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// The CPU governor is the sole EPSS writer. The display workloop can
// signal it, but must never inherit its register access or its locks.
static unsigned opdCpuEvent019;
extern "C" void opd_cpu_display_wake019(void) {
    thread_wakeup(event_t(&opdCpuEvent019));
}

static bool opdCpuWait019(bool asleep, unsigned ms) {
    if (asleep) {
        uint64_t deadline;
        clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
        if (assert_wait_deadline(event_t(&opdCpuEvent019), THREAD_UNINT, deadline) == THREAD_WAITING) {
            // If the transition raced with assert_wait, don't miss it.
            if (!opd2404_gop_asleep()) clear_wait(current_thread(), THREAD_AWAKENED);
            else thread_block(THREAD_CONTINUE_NULL);
        }
    } else {
        IOSleep(ms);
    }
    // Re-read even on timeout. Never apply an old sleep ceiling to a wake.
    return opd2404_gop_asleep && opd2404_gop_asleep();
}

// Catch actual work on a P domain during cold registration.  An isolated
// idle spike, a hot or unmeasured domain and background sleep are excluded.
// This only changes the load input, never the limits applied to the vote.
static uint64_t opdStartupLoad019(unsigned domain, uint64_t raw, uint64_t filtered,
                                  bool startup, bool asleep, bool game, int hottest) {
    if (!startup || asleep || game || !domain || hottest<=0 || hottest>=85000 ||
        raw < 320 || filtered < 120 || raw <= filtered) return filtered;
    return filtered + (raw-filtered)/2;
}

#if OPD_RUNTIME_041
// 038 was still showing the boot frames at +84s. Keep only the short
// busy-sample response while registration is delayed, not the cold floor.
// Never restart it after interaction, a real frame sequence or blanking.
struct OpdRegistration041 {
    bool closed = false;
    bool sample(uint64_t elapsed, uint64_t span, unsigned frames, bool touch,
                bool asleep, bool game) {
        if (!span || touch || asleep || game || frames >= 16 ||
            (elapsed >= span && elapsed-span >= span*3/4)) closed = true;
        return !closed && frames >= 3 && elapsed >= span;
    }
};
#endif
